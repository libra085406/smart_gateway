#!/usr/bin/env python3
"""SmartGateway 企业增强版 OTA 控制台（纯 Python 3 标准库，零依赖）"""

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import threading
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

BASE_DIR = Path(__file__).resolve().parent
DOWNLOAD_DIR = BASE_DIR / "download"
ARCHIVE_DIR = BASE_DIR / "archive"
BIN_PATH = DOWNLOAD_DIR / "gateway"
FILEINFO_PATH = BASE_DIR / "fileinfo.json"
META_PATH = BASE_DIR / "meta.json"

MAX_UPLOAD_BYTES = 100 * 1024 * 1024  # 100 MB
STATE_LOCK = threading.Lock()
REQUEST_LOGS = []
DEVICES = {}  # ip -> device telemetry
RUNTIME_FLAGS = {
    "paused": False,       # 紧急熔断开关
    "bad_sha1": False,     # 故障注入：模拟返回错误 SHA1
}


def now_str() -> str:
    return datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")


def time_hms() -> str:
    return datetime.datetime.now().strftime("%H:%M:%S")


def get_primary_ip() -> str:
    # 1. 优先从系统网卡中筛选真实物理局域网 IP，过滤代理/容器虚拟网卡
    virtual_prefixes = ("lo", "tun", "tap", "utun", "wg", "docker", "br-", "veth", "virbr", "sing", "meta", "mihomo", "tailscale")
    physical_prefixes = ("eth", "en", "end", "wlan", "wl")
    try:
        out = subprocess.check_output(
            ["ip", "-4", "-o", "addr", "show"], text=True, timeout=2
        )
        candidates = []
        for line in out.splitlines():
            m = re.search(r"^\d+:\s+(\S+)\s+inet\s+(\d+\.\d+\.\d+\.\d+)/", line)
            if not m:
                continue
            iface, ip = m.group(1), m.group(2)
            if ip.startswith("127.") or iface.startswith(virtual_prefixes):
                continue
            # 优先级：物理网卡(0) > 其他非虚拟网卡(1)；192.168/10 网段优先于 172 网段
            prio_iface = 0 if iface.startswith(physical_prefixes) else 1
            prio_net = 0 if (ip.startswith("192.168.") or ip.startswith("10.")) else 1
            candidates.append((prio_iface, prio_net, ip))
        if candidates:
            candidates.sort()
            return candidates[0][2]
    except Exception:
        pass

    # 2. 兜底方案
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("223.5.5.5", 80))
            return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"


def list_local_ips() -> list:
    primary = get_primary_ip()
    found = []
    seen = set()
    try:
        out = subprocess.check_output(
            ["ip", "-4", "-o", "addr", "show"], text=True, timeout=2
        )
        for line in out.splitlines():
            m = re.search(r"^\d+:\s+(\S+)\s+inet\s+(\d+\.\d+\.\d+\.\d+)/", line)
            if not m:
                continue
            iface, ip = m.group(1), m.group(2)
            if ip in seen:
                continue
            seen.add(ip)
            tag = "默认出口" if ip == primary else ("本机回环" if ip == "127.0.0.1" else iface)
            found.append({"ip": ip, "iface": iface, "label": f"{ip} ({tag})"})
    except Exception:
        pass

    if primary not in seen:
        found.insert(0, {"ip": primary, "iface": "default", "label": f"{primary} (默认出口)"})
        seen.add(primary)
    if "127.0.0.1" not in seen:
        found.append({"ip": "127.0.0.1", "iface": "lo", "label": "127.0.0.1 (本机自测)"})

    found.sort(key=lambda x: (0 if x["ip"] == primary else (2 if x["ip"] == "127.0.0.1" else 1)))
    return found


def detect_elf_arch(path: Path) -> dict:
    try:
        with path.open("rb") as f:
            hdr = f.read(20)
        if len(hdr) < 20 or hdr[:4] != b"\x7fELF":
            return {"arch": "非 ELF 文件", "code": "non-elf", "is_arm64": False}
        endian = "<" if hdr[5] == 1 else ">"
        machine = struct.unpack(endian + "H", hdr[18:20])[0]
        mapping = {
            183: ("ARM64 (aarch64 · R76S 匹配)", "arm64", True),
            62: ("x86_64 (仅 Debian 本机测试)", "x86_64", False),
            40: ("ARM32 (armhf · 不兼容 R76S)", "arm32", False),
            243: ("RISC-V", "riscv", False),
        }
        name, code, is_arm64 = mapping.get(machine, (f"其他 ELF (0x{machine:x})", "other", False))
        return {"arch": name, "code": code, "is_arm64": is_arm64}
    except OSError:
        return {"arch": "读取失败", "code": "err", "is_arm64": False}


def compute_hashes(path: Path) -> tuple:
    h1, h256 = hashlib.sha1(), hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(65536):
            h1.update(chunk)
            h256.update(chunk)
    return h1.hexdigest(), h256.hexdigest()


def corrupt_sha1(sha1: str) -> str:
    if not sha1:
        return "0" * 40
    last = "0" if sha1[-1].lower() != "0" else "f"
    return sha1[:-1] + last


def load_meta() -> dict:
    meta = {"current": None, "history": []}
    if META_PATH.exists():
        try:
            meta = json.loads(META_PATH.read_text(encoding="utf-8"))
        except Exception:
            pass
    elif BIN_PATH.exists() and FILEINFO_PATH.exists():
        try:
            fi = json.loads(FILEINFO_PATH.read_text(encoding="utf-8"))
            sha1, sha256 = compute_hashes(BIN_PATH)
            arch = detect_elf_arch(BIN_PATH)
            meta["current"] = {
                "major": int(fi.get("major", 0)),
                "minor": int(fi.get("minor", 0)),
                "patch": int(fi.get("patch", 0)),
                "sha1": fi.get("sha1", sha1),
                "sha256": sha256,
                "size": BIN_PATH.stat().st_size,
                "arch": arch["arch"],
                "is_arm64": arch["is_arm64"],
                "filename": "gateway",
                "note": "从本地文件自动导入",
                "updated_at": now_str(),
            }
        except Exception:
            pass

    cur = meta.get("current")
    if cur and BIN_PATH.exists():
        if "sha256" not in cur:
            _, cur["sha256"] = compute_hashes(BIN_PATH)
        if "is_arm64" not in cur:
            cur["is_arm64"] = bool(cur.get("arch_ok", detect_elf_arch(BIN_PATH)["is_arm64"]))
    return meta


def save_meta(meta: dict) -> None:
    META_PATH.write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")


def write_fileinfo(major: int, minor: int, patch: int, sha1: str) -> None:
    payload = {"major": major, "minor": minor, "patch": patch, "sha1": sha1}
    FILEINFO_PATH.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")


def add_log(ip: str, method: str, path: str, status: int, detail: str = "") -> None:
    REQUEST_LOGS.insert(
        0,
        {
            "time": time_hms(),
            "ip": ip,
            "method": method,
            "path": path,
            "status": status,
            "detail": detail,
        },
    )
    if len(REQUEST_LOGS) > 60:
        REQUEST_LOGS.pop()


def track_device(ip: str, event: str, status_tag: str) -> None:
    dev = DEVICES.setdefault(
        ip,
        {
            "ip": ip,
            "checks": 0,
            "downloads": 0,
            "last_seen": "",
            "last_event": "",
            "tag": "在线",
        },
    )
    dev["last_seen"] = time_hms()
    dev["last_event"] = event
    dev["tag"] = status_tag
    if event == "check":
        dev["checks"] += 1
    elif event == "download":
        dev["downloads"] += 1


HTML_PAGE = r"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8" />
<meta name="viewport" content="width=device-width, initial-scale=1.0" />
<title>SmartGateway OTA 控制台 · Pro</title>
<style>
  :root {
    --bg: #1a1b26;
    --card: #24283b;
    --card-2: #1f2335;
    --border: #3b4261;
    --text: #c0caf5;
    --muted: #787c99;
    --blue: #7aa2f7;
    --purple: #bb9af7;
    --green: #9ece6a;
    --amber: #e0af68;
    --red: #f7768e;
    --cyan: #7dcfff;
  }
  * { box-sizing: border-box; margin: 0; padding: 0; }
  body {
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", "Noto Sans SC", sans-serif;
    background: var(--bg);
    color: var(--text);
    line-height: 1.55;
    padding: 20px 24px 40px;
  }
  .container { max-width: 1220px; margin: 0 auto; }

  /* 顶部栏 */
  .header {
    display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center;
    gap: 14px; margin-bottom: 16px; padding-bottom: 14px; border-bottom: 1px solid var(--border);
  }
  .title-wrap h1 { font-size: 21px; font-weight: 700; color: #fff; display: flex; align-items: center; gap: 10px; }
  .dot { width: 10px; height: 10px; border-radius: 50%; background: var(--green); box-shadow: 0 0 10px var(--green); }
  .dot.paused { background: var(--red); box-shadow: 0 0 10px var(--red); }
  .subtitle { color: var(--muted); font-size: 12.5px; margin-top: 3px; }
  .header-right { display: flex; flex-wrap: wrap; align-items: center; gap: 10px; }
  .ip-select-wrap {
    background: var(--card); border: 1px solid var(--border); border-radius: 10px;
    padding: 6px 10px; display: flex; align-items: center; gap: 8px; font-size: 12.5px;
  }
  select {
    background: var(--card-2); color: var(--cyan); border: 1px solid var(--border);
    border-radius: 6px; padding: 4px 8px; font-family: "JetBrains Mono", monospace; font-size: 12.5px; outline: none;
  }

  /* 警示横幅 */
  .alert-bar {
    display: none; border-radius: 10px; padding: 10px 14px; margin-bottom: 14px;
    font-size: 13px; align-items: center; justify-content: space-between; gap: 12px;
  }
  .alert-bar.show { display: flex; }
  .alert-red { background: rgba(247, 118, 142, 0.14); border: 1px solid rgba(247, 118, 142, 0.45); color: #ffb3c1; }
  .alert-amber { background: rgba(224, 175, 104, 0.14); border: 1px solid rgba(224, 175, 104, 0.45); color: #f6d59c; }

  /* 4步向导 */
  .wizard {
    display: grid; grid-template-columns: repeat(4, 1fr); gap: 10px; margin-bottom: 16px;
  }
  @media (max-width: 900px) { .wizard { grid-template-columns: repeat(2, 1fr); } }
  .step {
    background: var(--card); border: 1px solid var(--border); border-radius: 11px;
    padding: 11px 13px; display: flex; align-items: flex-start; gap: 10px; transition: 0.2s;
  }
  .step.done { border-color: rgba(158, 206, 106, 0.5); background: rgba(158, 206, 106, 0.06); }
  .step-num {
    width: 24px; height: 24px; border-radius: 50%; flex-shrink: 0;
    background: var(--card-2); border: 1px solid var(--border);
    color: var(--muted); font-size: 12px; font-weight: 700;
    display: flex; align-items: center; justify-content: center;
  }
  .step.done .step-num { background: var(--green); color: #15161e; border-color: var(--green); }
  .step-title { font-size: 13px; font-weight: 600; color: #fff; }
  .step-desc { font-size: 11.5px; color: var(--muted); margin-top: 2px; }

  /* 企业控制条 */
  .ctrl-bar {
    background: var(--card); border: 1px solid var(--border); border-radius: 12px;
    padding: 12px 16px; margin-bottom: 18px;
    display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center; gap: 14px;
  }
  .ctrl-group { display: flex; flex-wrap: wrap; align-items: center; gap: 18px; }
  .toggle-item { display: flex; align-items: center; gap: 9px; font-size: 13px; }
  .switch { position: relative; width: 40px; height: 22px; display: inline-block; cursor: pointer; flex-shrink: 0; }
  .switch input { opacity: 0; width: 0; height: 0; }
  .slider {
    position: absolute; inset: 0; background: #3b4261; border-radius: 999px; transition: 0.2s;
  }
  .slider:before {
    content: ""; position: absolute; width: 16px; height: 16px; left: 3px; top: 3px;
    background: #fff; border-radius: 50%; transition: 0.2s;
  }
  input:checked + .slider.danger { background: var(--red); }
  input:checked + .slider.warn { background: var(--amber); }
  input:checked + .slider:before { transform: translateX(18px); }

  /* 主体两栏 */
  .grid { display: grid; grid-template-columns: 1.12fr 0.88fr; gap: 18px; }
  @media (max-width: 960px) { .grid { grid-template-columns: 1fr; } }
  .card {
    background: var(--card); border: 1px solid var(--border); border-radius: 14px;
    padding: 18px 20px; margin-bottom: 18px;
  }
  .card-title {
    font-size: 15px; font-weight: 600; color: #fff; margin-bottom: 13px;
    display: flex; justify-content: space-between; align-items: center; gap: 8px;
  }
  .badge {
    font-size: 11.5px; padding: 3px 9px; border-radius: 999px; font-weight: 600;
    display: inline-flex; align-items: center; gap: 5px; white-space: nowrap;
  }
  .badge-green { background: rgba(158, 206, 106, 0.16); color: var(--green); border: 1px solid rgba(158, 206, 106, 0.35); }
  .badge-amber { background: rgba(224, 175, 104, 0.16); color: var(--amber); border: 1px solid rgba(224, 175, 104, 0.35); }
  .badge-blue { background: rgba(122, 162, 247, 0.16); color: var(--blue); border: 1px solid rgba(122, 162, 247, 0.35); }
  .badge-red { background: rgba(247, 118, 142, 0.16); color: var(--red); border: 1px solid rgba(247, 118, 142, 0.35); }

  .kv-grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px; margin-bottom: 12px; }
  .kv { background: var(--card-2); border: 1px solid #2f354d; border-radius: 10px; padding: 11px 12px; }
  .kv-label { font-size: 11.5px; color: var(--muted); }
  .kv-val { font-size: 17px; font-weight: 700; color: #fff; margin-top: 3px; font-family: "JetBrains Mono", monospace; }

  .mono-box {
    background: var(--card-2); border: 1px solid #2f354d; border-radius: 10px;
    padding: 11px 13px; font-family: "JetBrains Mono", ui-monospace, monospace;
    font-size: 12px; color: var(--cyan); overflow-x: auto; white-space: pre;
  }
  .hint-box {
    background: rgba(122, 162, 247, 0.08); border-left: 3px solid var(--blue);
    border-radius: 6px; padding: 8px 11px; font-size: 12px; color: var(--text); margin-bottom: 10px;
  }
  .err-inline {
    display: none; background: rgba(247, 118, 142, 0.14); border: 1px solid rgba(247, 118, 142, 0.45);
    color: #ffb3c1; border-radius: 9px; padding: 10px 12px; font-size: 12.5px; margin-top: 10px;
  }
  .err-inline.show { display: block; }

  .dropzone {
    border: 2px dashed var(--border); border-radius: 12px; padding: 22px 16px;
    text-align: center; cursor: pointer; transition: 0.2s; background: var(--card-2); margin-bottom: 13px;
  }
  .dropzone:hover, .dropzone.dragover { border-color: var(--blue); background: rgba(122, 162, 247, 0.08); }
  .dropzone p { font-size: 13.5px; }
  .dropzone small { color: var(--muted); font-size: 12px; display: block; margin-top: 4px; }

  .form-row { display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px; margin-bottom: 11px; }
  label { display: block; font-size: 12px; color: var(--muted); margin-bottom: 4px; }
  input[type="number"], input[type="text"] {
    width: 100%; background: var(--card-2); border: 1px solid var(--border);
    color: #fff; border-radius: 8px; padding: 8px 10px; font-size: 13.5px; outline: none;
  }
  input:focus { border-color: var(--blue); }
  .check-row {
    display: flex; align-items: center; gap: 8px; margin-top: 11px; font-size: 12.5px; color: var(--muted);
    cursor: pointer; user-select: none;
  }
  .check-row input { width: 15px; height: 15px; accent-color: var(--amber); flex-shrink: 0; }

  .btn-row { display: flex; flex-wrap: wrap; gap: 9px; margin-top: 12px; }
  button, a.btn {
    border: none; border-radius: 8px; padding: 8px 14px; font-size: 12.5px; font-weight: 600;
    cursor: pointer; transition: 0.15s; text-decoration: none; display: inline-flex; align-items: center; gap: 6px;
  }
  .btn-primary { background: var(--blue); color: #15161e; }
  .btn-primary:hover { filter: brightness(1.1); }
  .btn-primary:disabled { opacity: 0.5; cursor: not-allowed; }
  .btn-ghost { background: var(--card-2); color: var(--text); border: 1px solid var(--border); }
  .btn-ghost:hover { border-color: var(--blue); color: #fff; }
  .btn-sm { padding: 5px 10px; font-size: 11.5px; }

  /* 列表与表格 */
  table { width: 100%; border-collapse: collapse; font-size: 12px; }
  th, td { text-align: left; padding: 8px 6px; border-bottom: 1px solid #2f354d; }
  th { color: var(--muted); font-weight: 600; }
  td code { color: var(--purple); font-family: "JetBrains Mono", monospace; }
  .scroll-list { max-height: 220px; overflow-y: auto; display: flex; flex-direction: column; gap: 7px; }
  .row-item {
    background: var(--card-2); border: 1px solid #2f354d; border-radius: 9px;
    padding: 8px 11px; font-size: 12px; display: flex; justify-content: space-between; align-items: center; gap: 10px;
  }
  .log-left { font-family: "JetBrains Mono", monospace; word-break: break-all; }
  .empty { color: var(--muted); font-size: 12.5px; text-align: center; padding: 16px 0; }
  .sha-sub { font-size: 11px; color: var(--muted); font-family: "JetBrains Mono", monospace; margin-top: 6px; word-break: break-all; }

  /* 弹窗使用指引 */
  .modal-mask {
    display: none; position: fixed; inset: 0; background: rgba(10, 11, 18, 0.72);
    z-index: 99; align-items: center; justify-content: center; padding: 20px;
  }
  .modal-mask.show { display: flex; }
  .modal {
    background: var(--card); border: 1px solid var(--border); border-radius: 14px;
    max-width: 680px; width: 100%; max-height: 85vh; overflow-y: auto; padding: 22px 24px;
  }
  .modal h2 { font-size: 17px; color: #fff; margin-bottom: 12px; }
  .modal ol { padding-left: 20px; font-size: 13px; display: flex; flex-direction: column; gap: 9px; }
  .modal code { background: var(--card-2); color: var(--cyan); padding: 1px 5px; border-radius: 4px; font-family: "JetBrains Mono", monospace; font-size: 12px; }

  .toast {
    position: fixed; right: 24px; bottom: 24px; background: #1f2335; color: #fff;
    border: 1px solid var(--blue); border-radius: 10px; padding: 10px 15px;
    font-size: 13px; box-shadow: 0 8px 24px rgba(0,0,0,0.45); opacity: 0;
    transform: translateY(12px); transition: 0.25s; pointer-events: none; z-index: 120;
  }
  .toast.show { opacity: 1; transform: translateY(0); }

  /* 防止长代码框撑破 Grid 布局，表格允许横向滚动 */
  .grid > div, .card { min-width: 0; }
  #devTableWrap { overflow-x: auto; -webkit-overflow-scrolling: touch; }
  #devTableWrap table { min-width: 420px; }

  /* 手机端窄屏自适应（不影响电脑端显示） */
  @media (max-width: 640px) {
    body { padding: 12px 12px 28px; }
    .card { padding: 14px; margin-bottom: 14px; }
    .header { gap: 10px; }
    .title-wrap h1 { font-size: 18px; flex-wrap: wrap; }
    .header-right { width: 100%; justify-content: space-between; }
    .ip-select-wrap { flex: 1; justify-content: space-between; min-width: 0; }
    .ip-select-wrap select { max-width: 155px; min-width: 0; }
    .alert-bar { flex-direction: column; align-items: flex-start; }
    .wizard { grid-template-columns: 1fr; gap: 8px; }
    .kv-grid { grid-template-columns: 1fr 1fr; }
    .kv-grid .kv:last-child { grid-column: span 2; }
    .form-row { grid-template-columns: 1fr; gap: 8px; }
    .card-title { flex-wrap: wrap; }
    .ctrl-bar { padding: 12px; gap: 10px; }
    .ctrl-group { gap: 12px; }
    .toggle-item > div span { display: block; margin-left: 0 !important; margin-top: 2px; }
    .mono-box { font-size: 11px; padding: 9px 10px; }
    .row-item { flex-wrap: wrap; }
    .toast { left: 12px; right: 12px; bottom: 16px; text-align: center; }
  }
</style>
</head>
<body>
<div class="container">
  <!-- 顶部标题与网卡切换 -->
  <div class="header">
    <div class="title-wrap">
      <h1><span class="dot" id="statusDot"></span>SmartGateway OTA 控制台 <span class="badge badge-blue">Pro</span></h1>
      <div class="subtitle">Debian 局域网固件发布中心 · 支持 ARM64 架构强校验、紧急熔断、断点续传与故障演练</div>
    </div>
    <div class="header-right">
      <div class="ip-select-wrap">
        <span style="color:var(--muted);">服务端 IP</span>
        <select id="ipSelect" onchange="onIpChange()"></select>
        <button class="btn-ghost btn-sm" onclick="copyText(getBaseUrl())">复制</button>
      </div>
      <button class="btn-ghost" onclick="toggleHelp(true)">📖 新手怎么用？</button>
    </div>
  </div>

  <!-- 动态警示横幅 -->
  <div class="alert-bar alert-red" id="pauseBanner">
    <span>🛑 <strong>紧急熔断已开启</strong>：当前所有设备的版本查询与固件下载均会被拦截并返回 503，防止问题版本扩散。</span>
    <button class="btn-ghost btn-sm" onclick="setFlag('paused', false)">立即恢复服务</button>
  </div>
  <div class="alert-bar alert-amber" id="faultBanner">
    <span>🧪 <strong>故障演练生效中</strong>：/fileinfo.json 正故意返回被篡改的 SHA1，用于测试 R76S 端校验拦截与自动删坏包逻辑！</span>
    <button class="btn-ghost btn-sm" onclick="setFlag('bad_sha1', false)">关闭演练</button>
  </div>

  <!-- 4步向导 -->
  <div class="wizard">
    <div class="step" id="step1">
      <div class="step-num">1</div>
      <div>
        <div class="step-title">发布新版固件</div>
        <div class="step-desc">拖入 make arm64 编出的 build/arm64/gateway</div>
      </div>
    </div>
    <div class="step" id="step2">
      <div class="step-num">2</div>
      <div>
        <div class="step-title">粘贴配置宏</div>
        <div class="step-desc">复制到 src/config.h 后重新编译部署</div>
      </div>
    </div>
    <div class="step" id="step3">
      <div class="step-num">3</div>
      <div>
        <div class="step-title">触发 R76S 升级</div>
        <div class="step-desc">在板子跑 /usr/local/bin/gateway ota-once</div>
      </div>
    </div>
    <div class="step" id="step4">
      <div class="step-num">4</div>
      <div>
        <div class="step-title">验收下载与校验</div>
        <div class="step-desc">看下方设备表亮绿且 sha1sum 一致</div>
      </div>
    </div>
  </div>

  <!-- 企业级管控条 -->
  <div class="ctrl-bar">
    <div class="ctrl-group">
      <div class="toggle-item">
        <label class="switch"><input type="checkbox" id="swPause" onchange="setFlag('paused', this.checked)"><span class="slider danger"></span></label>
        <div>
          <strong style="color:#fff;">紧急熔断（暂停下发）</strong>
          <span style="color:var(--muted);font-size:12px;margin-left:6px;">返回 503 阻止设备升级</span>
        </div>
      </div>
      <div class="toggle-item">
        <label class="switch"><input type="checkbox" id="swFault" onchange="setFlag('bad_sha1', this.checked)"><span class="slider warn"></span></label>
        <div>
          <strong style="color:#fff;">故障注入：模拟 SHA1 篡改</strong>
          <span style="color:var(--muted);font-size:12px;margin-left:6px;">演练设备端拒收坏包</span>
        </div>
      </div>
    </div>
    <span class="badge badge-green">已支持 HTTP Range 断点续传</span>
  </div>

  <!-- 主体两栏 -->
  <div class="grid">
    <!-- 左栏 -->
    <div>
      <!-- 卡片1：线上固件状态 -->
      <div class="card">
        <div class="card-title">
          <span>当前线上固件状态</span>
          <span id="archBadge" class="badge badge-blue">未发布</span>
        </div>
        <div class="kv-grid">
          <div class="kv">
            <div class="kv-label">线上版本号</div>
            <div class="kv-val" id="curVersion">--</div>
          </div>
          <div class="kv">
            <div class="kv-label">文件大小</div>
            <div class="kv-val" id="curSize">--</div>
          </div>
          <div class="kv">
            <div class="kv-label">发布时间</div>
            <div class="kv-val" id="curTime" style="font-size:12.5px;margin-top:7px;">--</div>
          </div>
        </div>
        <label>实际下发给 R76S 的 /fileinfo.json 响应内容</label>
        <div class="mono-box" id="fileinfoBox">尚未发布固件，请在下方上传 build/arm64/gateway</div>
        <div class="sha-sub" id="sha256Box"></div>
        <div class="btn-row">
          <a class="btn btn-ghost" href="/fileinfo.json" target="_blank">预览 /fileinfo.json</a>
          <a class="btn btn-ghost" href="/download/gateway" target="_blank">下载 gateway 测试</a>
        </div>
      </div>

      <!-- 卡片2：发布新版本 -->
      <div class="card">
        <div class="card-title">
          <span>步骤 1 · 发布新版本固件</span>
          <span class="badge badge-green" id="guardTag">🛡️ ARM64 严检已开启</span>
        </div>
        <div class="dropzone" id="dropzone">
          <input type="file" id="fileInput" hidden />
          <p id="fileLabel">点击选择或拖拽编译好的 <strong>gateway</strong> 二进制文件到此处</p>
          <small>常规部署请上传 build/arm64/gateway（Debian 执行 make arm64 或 R76S 原生编译）</small>
        </div>
        <div class="form-row">
          <div>
            <label>主版本号 (Major)</label>
            <input type="number" id="inMajor" min="0" value="3" />
          </div>
          <div>
            <label>次版本号 (Minor)</label>
            <input type="number" id="inMinor" min="0" value="0" />
          </div>
          <div>
            <label>修订号 (Patch · 比板子高即可)</label>
            <input type="number" id="inPatch" min="0" value="1" />
          </div>
        </div>
        <div>
          <label>更新说明（可选，仅记录在控制台历史里）</label>
          <input type="text" id="inNote" placeholder="例如：修复双缓冲锁顺序与蓝牙拆包逻辑" />
        </div>
        <label class="check-row">
          <input type="checkbox" id="chkAllowAny" onchange="updateGuardTag()" />
          <span><strong>本机测试模式</strong>：允许上传 x86_64 或非 ARM64 文件（正式给 R76S 发包请保持不勾选）</span>
        </label>
        <div class="err-inline" id="uploadErr"></div>
        <div class="btn-row">
          <button class="btn-primary" id="btnPublish" onclick="publishFirmware()">🚀 发布新版本</button>
        </div>
      </div>
    </div>

    <!-- 右栏 -->
    <div>
      <!-- 卡片3：配置与命令 -->
      <div class="card">
        <div class="card-title">
          <span>步骤 2 & 3 · 哪里要改？（直接复制）</span>
          <button class="btn-primary btn-sm" onclick="copyConfig()">复制配置宏</button>
        </div>
        <div class="hint-box">
          📁 打开 <strong>smart_gateway/src/config.h</strong>，把下面 2 行替换进去，再执行 <strong>make deploy-arm64 PEER=root@&lt;R76S_IP&gt;</strong>（注意：板子本地版本要比线上低，例如 3.0.0）
        </div>
        <div class="mono-box" id="configSnippet">加载中...</div>

        <div style="display:flex;justify-content:space-between;align-items:center;margin:13px 0 6px;">
          <label style="margin:0;">📟 复制到 R76S 终端执行（一步测试连通 + 触发 OTA + 校验）</label>
          <button class="btn-ghost btn-sm" onclick="copyCmd()">复制命令</button>
        </div>
        <div class="mono-box" id="r76sCmdBox">加载中...</div>
      </div>

      <!-- 卡片4：接入设备看板 -->
      <div class="card">
        <div class="card-title">
          <span>已接入设备看板（按 IP 追踪）</span>
          <span class="badge badge-blue" id="devCountBadge">0 台设备</span>
        </div>
        <div id="devTableWrap"><div class="empty">等待 R76S 接入（在板子运行 curl 或 gateway ota-once 后自动出现）</div></div>
      </div>

      <!-- 卡片5：实时日志 -->
      <div class="card">
        <div class="card-title">
          <span>实时请求日志（每 3 秒刷新）</span>
          <button class="btn-ghost btn-sm" onclick="clearLogs()">清空</button>
        </div>
        <div class="scroll-list" id="logList">
          <div class="empty">暂无请求记录</div>
        </div>
      </div>

      <!-- 卡片6：历史归档 -->
      <div class="card">
        <div class="card-title"><span>历史版本归档（一键回滚）</span></div>
        <div class="scroll-list" id="histList">
          <div class="empty">暂无历史归档</div>
        </div>
      </div>
    </div>
  </div>
</div>

<!-- 新手引导弹窗 -->
<div class="modal-mask" id="helpModal" onclick="if(event.target===this)toggleHelp(false)">
  <div class="modal">
    <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:10px;">
      <h2>📖 3 分钟看懂 SmartGateway OTA 怎么玩</h2>
      <button class="btn-ghost btn-sm" onclick="toggleHelp(false)">关闭</button>
    </div>
    <ol>
      <li><strong>记住分工：</strong>Debian 笔记本跑这个网页，扮演“云端 OTA 升级服务器”；NanoPi R76S 跑 <code>gateway</code>，扮演“被升级的网关设备”。两台机子连同一个路由器（或同一个手机热点）。</li>
      <li><strong>核对右上角 IP：</strong>如果电脑同时连了多个网，从右上角下拉框选和 R76S 在<strong>同一网段</strong>的 IP（如 <code>192.168.10.x</code>）。如果只想在 Debian 本机自己测自己，选 <code>127.0.0.1</code>。</li>
      <li><strong>部署旧版并编译新版：</strong>先在 Debian 把右上角 2 行宏贴进 <code>src/config.h</code>（保持版本 <code>3.0.0</code>），执行 <code>make deploy-arm64 PEER=root@&lt;R76S_IP&gt;</code> 推给 R76S；再把 <code>GW_VERSION_PATCH</code> 改成 <code>1</code> 执行 <code>make arm64</code>，产出新版 <code>build/arm64/gateway</code>。</li>
      <li><strong>上传发包：</strong>把新版 <code>build/arm64/gateway</code> 拖进左侧上传框，版本号填 <code>3.0.1</code>，点发布。系统会自动校验是不是 ARM64 并算好 SHA1。</li>
      <li><strong>板端触发升级：</strong>在 R76S 终端执行 <code>/usr/local/bin/gateway ota-once</code>，核对 <code>/tmp/gateway.update</code> 的哈希与版本号（源码目录调试时也可以直接跑 <code>./build/arm64/gateway ota-once</code>）。</li>
      <li><strong>进阶演练：</strong>测通后打开顶部「模拟 SHA1 篡改」再跑一次，观察板子是否打印校验失败并自动删掉坏包；再试「紧急熔断」，观察板子是否准确拦截 503。</li>
    </ol>
  </div>
</div>

<div class="toast" id="toast"></div>

<script>
let selectedFile = null;
let serverPort = 8080;
let selectedIp = localStorage.getItem("ota_selected_ip") || "";
let copiedConfig = localStorage.getItem("ota_copied_cfg") === "1";

function esc(s) {
  return String(s ?? "").replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
}

function fmtBytes(b) {
  if (b == null) return "--";
  if (b < 1024) return b + " B";
  if (b < 1024 * 1024) return (b / 1024).toFixed(1) + " KB";
  return (b / (1024 * 1024)).toFixed(2) + " MB";
}

function toast(msg) {
  const el = document.getElementById("toast");
  el.textContent = msg;
  el.classList.add("show");
  setTimeout(() => el.classList.remove("show"), 2500);
}

function getBaseUrl() {
  const ip = selectedIp || "127.0.0.1";
  return `http://${ip}:${serverPort}`;
}

function updateSnippets() {
  const base = getBaseUrl();
  document.getElementById("configSnippet").textContent =
    `#define GW_OTA_URL_FILEINFO     "${base}/fileinfo.json"\n` +
    `#define GW_OTA_URL_DOWNLOAD     "${base}/download/gateway"`;
  document.getElementById("r76sCmdBox").textContent =
    `# 1. 测连通性\ncurl ${base}/fileinfo.json\n` +
    `# 2. 触发单次 OTA 并核对哈希与新版本号（源码目录调试可换成 ./build/arm64/gateway）\n` +
    `/usr/local/bin/gateway ota-once && sha1sum /tmp/gateway.update && chmod +x /tmp/gateway.update && /tmp/gateway.update version`;
}

function onIpChange() {
  selectedIp = document.getElementById("ipSelect").value;
  localStorage.setItem("ota_selected_ip", selectedIp);
  updateSnippets();
  toast("已切换服务端地址为 " + getBaseUrl());
}

function fallbackCopy(txt, okMsg) {
  const ta = document.createElement("textarea");
  ta.value = txt;
  ta.style.position = "fixed";
  ta.style.opacity = "0";
  document.body.appendChild(ta);
  ta.select();
  try {
    document.execCommand("copy");
    toast(okMsg);
  } catch (e) {
    toast("复制失败，请手动选中");
  }
  document.body.removeChild(ta);
}

function copyText(txt, okMsg = "已复制到剪贴板") {
  if (navigator.clipboard && window.isSecureContext) {
    navigator.clipboard.writeText(txt).then(() => toast(okMsg)).catch(() => fallbackCopy(txt, okMsg));
  } else {
    fallbackCopy(txt, okMsg);
  }
}

function copyConfig() {
  copiedConfig = true;
  localStorage.setItem("ota_copied_cfg", "1");
  copyText(document.getElementById("configSnippet").textContent, "已复制！请贴入 src/config.h 并重新编译部署");
  document.getElementById("step2").classList.add("done");
}

function copyCmd() {
  copyText(document.getElementById("r76sCmdBox").textContent, "已复制 R76S 测试命令");
}

function toggleHelp(show) {
  document.getElementById("helpModal").classList.toggle("show", show);
}

function updateGuardTag() {
  const allowAny = document.getElementById("chkAllowAny").checked;
  const tag = document.getElementById("guardTag");
  tag.textContent = allowAny ? "⚠️ 本机测试模式（已放宽校验）" : "🛡️ ARM64 严检已开启";
  tag.className = "badge " + (allowAny ? "badge-amber" : "badge-green");
}

const dropzone = document.getElementById("dropzone");
const fileInput = document.getElementById("fileInput");
dropzone.addEventListener("click", () => fileInput.click());
fileInput.addEventListener("change", () => { if (fileInput.files.length) pickFile(fileInput.files[0]); });
dropzone.addEventListener("dragover", e => { e.preventDefault(); dropzone.classList.add("dragover"); });
dropzone.addEventListener("dragleave", () => dropzone.classList.remove("dragover"));
dropzone.addEventListener("drop", e => {
  e.preventDefault();
  dropzone.classList.remove("dragover");
  if (e.dataTransfer.files.length) pickFile(e.dataTransfer.files[0]);
});

function pickFile(f) {
  selectedFile = f;
  document.getElementById("uploadErr").classList.remove("show");
  document.getElementById("fileLabel").innerHTML = `已选择：<strong>${esc(f.name)}</strong>（${fmtBytes(f.size)}）`;
}

async function publishFirmware() {
  const errEl = document.getElementById("uploadErr");
  errEl.classList.remove("show");
  if (!selectedFile) { toast("请先选择要发布的 gateway 文件"); return; }

  const major = document.getElementById("inMajor").value;
  const minor = document.getElementById("inMinor").value;
  const patch = document.getElementById("inPatch").value;
  const note = document.getElementById("inNote").value.trim();
  const strict = document.getElementById("chkAllowAny").checked ? "0" : "1";

  const btn = document.getElementById("btnPublish");
  btn.disabled = true;
  btn.textContent = "校验 ELF 与计算哈希...";

  try {
    const qs = new URLSearchParams({ major, minor, patch, note, strict, filename: selectedFile.name });
    const res = await fetch(`/api/upload?${qs.toString()}`, {
      method: "POST",
      headers: { "Content-Type": "application/octet-stream" },
      body: selectedFile
    });
    const data = await res.json();
    if (!res.ok) {
      errEl.textContent = "🚫 " + (data.error || "发布被拒绝");
      errEl.classList.add("show");
      return;
    }
    toast(`v${major}.${minor}.${patch} 发布成功（${data.arch}）`);
    selectedFile = null;
    fileInput.value = "";
    document.getElementById("fileLabel").innerHTML = '点击选择或拖拽编译好的 <strong>gateway</strong> 二进制文件到此处';
    document.getElementById("inNote").value = "";
    document.getElementById("inPatch").value = Number(patch) + 1;
    refreshStatus();
  } catch (err) {
    errEl.textContent = "网络错误：" + err.message;
    errEl.classList.add("show");
  } finally {
    btn.disabled = false;
    btn.textContent = "🚀 发布新版本";
  }
}

async function setFlag(key, val) {
  const res = await fetch("/api/settings", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ [key]: val })
  });
  if (res.ok) {
    toast(key === "paused" ? (val ? "已开启紧急熔断（503）" : "已恢复 OTA 正常下发") : (val ? "已开启 SHA1 篡改演练" : "已恢复正常 SHA1 校验"));
    refreshStatus();
  }
}

async function rollback(archiveFile) {
  if (!confirm(`确定将线上版本回滚到 ${archiveFile} 吗？`)) return;
  const res = await fetch(`/api/rollback?file=${encodeURIComponent(archiveFile)}`, { method: "POST" });
  const data = await res.json();
  if (res.ok) { toast("已回滚到 " + data.version); refreshStatus(); }
  else { toast("回滚失败：" + (data.error || "")); }
}

async function clearLogs() {
  await fetch("/api/clear-logs", { method: "POST" });
  refreshStatus();
}

async function refreshStatus() {
  try {
    const res = await fetch("/api/status");
    const d = await res.json();
    serverPort = d.port;

    // 填充多网卡下拉框（保留用户当前选择）
    const sel = document.getElementById("ipSelect");
    const ipValues = (d.ips || []).map(x => x.ip);
    if (!selectedIp || !ipValues.includes(selectedIp)) {
      selectedIp = d.default_ip || (ipValues[0] || "127.0.0.1");
    }
    const sig = ipValues.join(",");
    if (sel.dataset.sig !== sig) {
      sel.innerHTML = (d.ips || []).map(x => `<option value="${esc(x.ip)}">${esc(x.label)}</option>`).join("");
      sel.dataset.sig = sig;
    }
    sel.value = selectedIp;
    updateSnippets();

    // 开关与状态横幅
    const paused = !!d.flags.paused;
    const badSha = !!d.flags.bad_sha1;
    document.getElementById("swPause").checked = paused;
    document.getElementById("swFault").checked = badSha;
    document.getElementById("pauseBanner").classList.toggle("show", paused);
    document.getElementById("faultBanner").classList.toggle("show", badSha);
    document.getElementById("statusDot").classList.toggle("paused", paused);

    // 当前版本
    const cur = d.current;
    const badge = document.getElementById("archBadge");
    if (cur) {
      document.getElementById("curVersion").textContent = `v${cur.major}.${cur.minor}.${cur.patch}`;
      document.getElementById("curSize").textContent = fmtBytes(cur.size);
      document.getElementById("curTime").textContent = cur.updated_at || "--";
      badge.textContent = cur.arch || "未知";
      badge.className = "badge " + (cur.is_arm64 ? "badge-green" : "badge-amber");
      document.getElementById("fileinfoBox").textContent = JSON.stringify(d.effective_fileinfo, null, 2);
      document.getElementById("sha256Box").textContent = cur.sha256 ? `SHA-256（参考）: ${cur.sha256}` : "";
    } else {
      document.getElementById("curVersion").textContent = "--";
      document.getElementById("curSize").textContent = "--";
      document.getElementById("curTime").textContent = "--";
      badge.textContent = "未发布";
      badge.className = "badge badge-blue";
      document.getElementById("sha256Box").textContent = "";
    }

    // 设备看板
    const devs = d.devices || [];
    document.getElementById("devCountBadge").textContent = `${devs.length} 台设备`;
    const devWrap = document.getElementById("devTableWrap");
    if (devs.length) {
      devWrap.innerHTML = `<table>
        <thead><tr><th>设备 IP</th><th>查版本</th><th>下载包</th><th>最近活跃</th><th>状态</th></tr></thead>
        <tbody>${devs.map(dev => {
          const cls = dev.downloads > 0 ? "badge-green" : (dev.tag.includes("拦截") ? "badge-red" : "badge-blue");
          return `<tr>
            <td><code>${esc(dev.ip)}</code></td>
            <td>${dev.checks} 次</td>
            <td>${dev.downloads} 次</td>
            <td style="color:var(--muted);">${esc(dev.last_seen)}</td>
            <td><span class="badge ${cls}">${esc(dev.tag)}</span></td>
          </tr>`;
        }).join("")}</tbody></table>`;
    } else {
      devWrap.innerHTML = '<div class="empty">等待 R76S 接入（在板子运行 curl 或 gateway ota-once 后自动出现）</div>';
    }

    // 更新 4 步向导进度
    const hasCheck = devs.some(x => x.checks > 0);
    const hasDl = devs.some(x => x.downloads > 0);
    document.getElementById("step1").classList.toggle("done", !!cur);
    document.getElementById("step2").classList.toggle("done", copiedConfig || hasCheck || hasDl);
    document.getElementById("step3").classList.toggle("done", hasCheck || hasDl);
    document.getElementById("step4").classList.toggle("done", hasDl);

    // 实时日志
    const logEl = document.getElementById("logList");
    if (d.logs && d.logs.length) {
      logEl.innerHTML = d.logs.map(l => {
        const cls = l.status < 400 ? "badge-green" : (l.status === 503 ? "badge-amber" : "badge-red");
        return `<div class="row-item">
          <div class="log-left">
            <span style="color:var(--muted);margin-right:7px;">${esc(l.time)}</span>
            <span style="color:var(--purple);margin-right:7px;">${esc(l.ip)}</span>
            <span>${esc(l.method)} ${esc(l.path)}</span>
            ${l.detail ? `<span style="color:var(--muted);"> · ${esc(l.detail)}</span>` : ""}
          </div>
          <span class="badge ${cls}">${l.status}</span>
        </div>`;
      }).join("");
    } else {
      logEl.innerHTML = '<div class="empty">暂无请求记录</div>';
    }

    // 历史回滚
    const histEl = document.getElementById("histList");
    if (d.history && d.history.length) {
      histEl.innerHTML = d.history.map(h => `
        <div class="row-item">
          <div>
            <div><strong>v${h.major}.${h.minor}.${h.patch}</strong>
              <span style="color:var(--muted);margin-left:6px;">${fmtBytes(h.size)} · ${esc(h.arch || "")}</span>
            </div>
            <div style="color:var(--muted);font-size:11px;margin-top:2px;">
              ${esc(h.updated_at)} ${h.note ? "· " + esc(h.note) : ""}
            </div>
          </div>
          <button class="btn-ghost btn-sm" onclick="rollback('${esc(h.archive_file)}')">回滚</button>
        </div>
      `).join("");
    } else {
      histEl.innerHTML = '<div class="empty">暂无历史归档</div>';
    }
  } catch (e) {}
}

refreshStatus();
setInterval(refreshStatus, 3000);
</script>
</body>
</html>
"""


class OTAHandler(BaseHTTPRequestHandler):
    server_port = 8080

    def log_message(self, format, *args):
        pass

    def _send_json(self, status: int, obj: dict) -> None:
        raw = json.dumps(obj, ensure_ascii=False, indent=2).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(raw)

    def _serve_fileinfo(self, head_only: bool = False) -> None:
        client_ip = self.client_address[0]
        with STATE_LOCK:
            if RUNTIME_FLAGS["paused"]:
                add_log(client_ip, self.command, "/fileinfo.json", 503, "紧急熔断已拦截")
                track_device(client_ip, "check", "熔断拦截")
                self._send_json(503, {"error": "OTA service paused by kill switch"})
                return
            if not FILEINFO_PATH.exists():
                add_log(client_ip, self.command, "/fileinfo.json", 404, "尚未发布版本")
                self._send_json(404, {"error": "fileinfo.json not ready"})
                return
            fi = json.loads(FILEINFO_PATH.read_text(encoding="utf-8"))
            detail = f"返回 v{fi['major']}.{fi['minor']}.{fi['patch']}"
            tag = "已查版本"
            if RUNTIME_FLAGS["bad_sha1"]:
                fi["sha1"] = corrupt_sha1(fi.get("sha1", ""))
                detail += " (⚠️ 注入错误SHA1)"
                tag = "演练中"
            raw = (json.dumps(fi, indent=2) + "\n").encode("utf-8")
            add_log(client_ip, self.command, "/fileinfo.json", 200, detail)
            track_device(client_ip, "check", tag)

        self.send_response(200)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        if not head_only:
            self.wfile.write(raw)

    def _serve_binary(self, head_only: bool = False) -> None:
        client_ip = self.client_address[0]
        with STATE_LOCK:
            if RUNTIME_FLAGS["paused"]:
                add_log(client_ip, self.command, "/download/gateway", 503, "紧急熔断已拦截")
                track_device(client_ip, "blocked", "熔断拦截")
                self._send_json(503, {"error": "OTA download paused"})
                return
            if not BIN_PATH.exists():
                add_log(client_ip, self.command, "/download/gateway", 404, "固件文件不存在")
                self._send_json(404, {"error": "gateway binary not ready"})
                return
            size = BIN_PATH.stat().st_size

        # 支持 HTTP Range 断点续传
        range_hdr = self.headers.get("Range")
        start, end = 0, size - 1
        status_code = 200
        if range_hdr and range_hdr.startswith("bytes="):
            m = re.match(r"bytes=(\d*)-(\d*)", range_hdr.strip())
            if m:
                s_str, e_str = m.group(1), m.group(2)
                if s_str:
                    start = int(s_str)
                    end = int(e_str) if e_str else size - 1
                elif e_str:
                    suffix = int(e_str)
                    start = max(0, size - suffix)
                    end = size - 1
                if start >= size or start > end:
                    self.send_response(416)
                    self.send_header("Content-Range", f"bytes */{size}")
                    self.end_headers()
                    return
                end = min(end, size - 1)
                status_code = 206

        send_len = end - start + 1
        with STATE_LOCK:
            detail = f"{send_len} B" + (f" (断点续传 {start}-{end})" if status_code == 206 else "")
            add_log(client_ip, self.command, "/download/gateway", status_code, detail)
            if not head_only:
                track_device(client_ip, "download", "已下载固件")

        self.send_response(status_code)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Disposition", 'attachment; filename="gateway"')
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(send_len))
        if status_code == 206:
            self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
        self.end_headers()

        if not head_only:
            with BIN_PATH.open("rb") as f:
                f.seek(start)
                remain = send_len
                while remain > 0:
                    chunk = f.read(min(65536, remain))
                    if not chunk:
                        break
                    self.wfile.write(chunk)
                    remain -= len(chunk)

    def do_HEAD(self):
        path = urllib.parse.urlparse(self.path).path
        if path == "/fileinfo.json":
            self._serve_fileinfo(head_only=True)
        elif path == "/download/gateway":
            self._serve_binary(head_only=True)
        else:
            self.send_response(404)
            self.end_headers()

    def do_GET(self):
        path = urllib.parse.urlparse(self.path).path
        if path in ("/", "/index.html"):
            raw = HTML_PAGE.encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)
        elif path == "/fileinfo.json":
            self._serve_fileinfo(head_only=False)
        elif path == "/download/gateway":
            self._serve_binary(head_only=False)
        elif path == "/api/status":
            with STATE_LOCK:
                meta = load_meta()
                cur = meta.get("current")
                eff_fi = None
                if cur:
                    sha = corrupt_sha1(cur["sha1"]) if RUNTIME_FLAGS["bad_sha1"] else cur["sha1"]
                    eff_fi = {"major": cur["major"], "minor": cur["minor"], "patch": cur["patch"], "sha1": sha}
                payload = {
                    "default_ip": get_primary_ip(),
                    "ips": list_local_ips(),
                    "port": self.server_port,
                    "flags": dict(RUNTIME_FLAGS),
                    "current": cur,
                    "effective_fileinfo": eff_fi,
                    "history": meta.get("history", []),
                    "devices": list(DEVICES.values()),
                    "logs": list(REQUEST_LOGS),
                }
            self._send_json(200, payload)
        else:
            self._send_json(404, {"error": "Not Found"})

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)

        if parsed.path == "/api/upload":
            try:
                major = int(qs.get("major", ["0"])[0])
                minor = int(qs.get("minor", ["0"])[0])
                patch = int(qs.get("patch", ["0"])[0])
                if major < 0 or minor < 0 or patch < 0:
                    raise ValueError()
            except ValueError:
                self._send_json(400, {"error": "版本号必须为非负整数"})
                return

            strict = qs.get("strict", ["1"])[0] == "1"
            length = int(self.headers.get("Content-Length", "0"))
            if length <= 0 or length > MAX_UPLOAD_BYTES:
                self._send_json(400, {"error": "文件大小异常（需在 1B ~ 100MB 之间）"})
                return

            note = qs.get("note", [""])[0][:120]
            filename = qs.get("filename", ["gateway"])[0][:80]
            DOWNLOAD_DIR.mkdir(parents=True, exist_ok=True)
            ARCHIVE_DIR.mkdir(parents=True, exist_ok=True)

            tmp_path = DOWNLOAD_DIR / ".gateway.tmp"
            h1, h256 = hashlib.sha1(), hashlib.sha256()
            remaining = length
            with tmp_path.open("wb") as f:
                while remaining > 0:
                    chunk = self.rfile.read(min(65536, remaining))
                    if not chunk:
                        break
                    f.write(chunk)
                    h1.update(chunk)
                    h256.update(chunk)
                    remaining -= len(chunk)

            if remaining != 0:
                tmp_path.unlink(missing_ok=True)
                self._send_json(400, {"error": "上传中断，文件不完整"})
                return

            arch = detect_elf_arch(tmp_path)
            if strict and not arch["is_arm64"]:
                tmp_path.unlink(missing_ok=True)
                with STATE_LOCK:
                    add_log(self.client_address[0], "POST", "/api/upload", 400, f"严检拦截: {arch['arch']}")
                self._send_json(
                    400,
                    {
                        "error": f"发布已拦截！检测到【{arch['arch']}】，无法在 NanoPi R76S (ARM64) 上运行。"
                                 f"如仅用于 Debian 本机自测，请先勾选下方「本机测试模式」再发布。"
                    },
                )
                return

            sha1, sha256 = h1.hexdigest(), h256.hexdigest()
            with STATE_LOCK:
                meta = load_meta()
                if BIN_PATH.exists() and meta.get("current"):
                    old = meta["current"]
                    ts = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
                    arc_name = f"gateway_v{old['major']}.{old['minor']}.{old['patch']}_{ts}.bin"
                    shutil.copy2(BIN_PATH, ARCHIVE_DIR / arc_name)
                    old_rec = dict(old)
                    old_rec["archive_file"] = arc_name
                    meta.setdefault("history", []).insert(0, old_rec)
                    meta["history"] = meta["history"][:10]

                os.replace(tmp_path, BIN_PATH)
                write_fileinfo(major, minor, patch, sha1)
                meta["current"] = {
                    "major": major,
                    "minor": minor,
                    "patch": patch,
                    "sha1": sha1,
                    "sha256": sha256,
                    "size": length,
                    "arch": arch["arch"],
                    "is_arm64": arch["is_arm64"],
                    "filename": filename,
                    "note": note,
                    "updated_at": now_str(),
                }
                save_meta(meta)
                add_log(self.client_address[0], "POST", "/api/upload", 200, f"发布 v{major}.{minor}.{patch} ({arch['code']})")

            self._send_json(200, {"ok": True, "sha1": sha1, "arch": arch["arch"]})

        elif parsed.path == "/api/settings":
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length) if length > 0 else b"{}"
            try:
                body = json.loads(raw.decode("utf-8"))
            except Exception:
                self._send_json(400, {"error": "JSON 无效"})
                return
            with STATE_LOCK:
                if "paused" in body:
                    RUNTIME_FLAGS["paused"] = bool(body["paused"])
                    add_log(self.client_address[0], "POST", "/api/settings", 200, "开启熔断" if RUNTIME_FLAGS["paused"] else "恢复下发")
                if "bad_sha1" in body:
                    RUNTIME_FLAGS["bad_sha1"] = bool(body["bad_sha1"])
                    add_log(self.client_address[0], "POST", "/api/settings", 200, "开启SHA1篡改演练" if RUNTIME_FLAGS["bad_sha1"] else "关闭演练")
            self._send_json(200, {"ok": True, "flags": dict(RUNTIME_FLAGS)})

        elif parsed.path == "/api/rollback":
            arc_name = Path(qs.get("file", [""])[0]).name
            arc_path = ARCHIVE_DIR / arc_name
            if not arc_name or not arc_path.exists():
                self._send_json(404, {"error": "归档文件不存在"})
                return

            with STATE_LOCK:
                meta = load_meta()
                target = next((h for h in meta.get("history", []) if h.get("archive_file") == arc_name), None)
                if not target:
                    self._send_json(404, {"error": "未找到归档记录"})
                    return

                # 回滚前先归档当前线上版本，防止最新版直接丢失
                if BIN_PATH.exists() and meta.get("current"):
                    old = meta["current"]
                    ts = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
                    old_arc = f"gateway_v{old['major']}.{old['minor']}.{old['patch']}_{ts}.bin"
                    shutil.copy2(BIN_PATH, ARCHIVE_DIR / old_arc)
                    old_rec = dict(old)
                    old_rec["archive_file"] = old_arc
                    meta.setdefault("history", []).insert(0, old_rec)
                    meta["history"] = meta["history"][:10]

                # 先拷贝到临时文件再原子替换，防止设备下载到半截文件
                tmp_path = DOWNLOAD_DIR / ".gateway.rollback.tmp"
                shutil.copy2(arc_path, tmp_path)
                os.replace(tmp_path, BIN_PATH)

                sha1, sha256 = compute_hashes(BIN_PATH)
                arch = detect_elf_arch(BIN_PATH)
                write_fileinfo(target["major"], target["minor"], target["patch"], sha1)
                meta["current"] = {
                    "major": target["major"],
                    "minor": target["minor"],
                    "patch": target["patch"],
                    "sha1": sha1,
                    "sha256": sha256,
                    "size": BIN_PATH.stat().st_size,
                    "arch": arch["arch"],
                    "is_arm64": arch["is_arm64"],
                    "filename": "gateway",
                    "note": f"回滚自 {arc_name}",
                    "updated_at": now_str(),
                }
                save_meta(meta)
                ver = f"v{target['major']}.{target['minor']}.{target['patch']}"
                add_log(self.client_address[0], "POST", "/api/rollback", 200, f"回滚至 {ver}")

            self._send_json(200, {"ok": True, "version": ver})

        elif parsed.path == "/api/clear-logs":
            with STATE_LOCK:
                REQUEST_LOGS.clear()
                DEVICES.clear()
            self._send_json(200, {"ok": True})
        else:
            self._send_json(404, {"error": "Not Found"})


def main():
    parser = argparse.ArgumentParser(description="SmartGateway 企业增强版 OTA 控制台")
    parser.add_argument("--host", default="0.0.0.0", help="监听地址（默认 0.0.0.0）")
    parser.add_argument("--port", type=int, default=8080, help="监听端口（默认 8080）")
    args = parser.parse_args()

    DOWNLOAD_DIR.mkdir(parents=True, exist_ok=True)
    ARCHIVE_DIR.mkdir(parents=True, exist_ok=True)
    OTAHandler.server_port = args.port

    lan_ip = get_primary_ip()
    print("================================================")
    print("  SmartGateway OTA 控制台 Pro 已启动")
    print(f"  本机控制台: http://127.0.0.1:{args.port}")
    print(f"  局域网地址: http://{lan_ip}:{args.port}")
    print("================================================")

    httpd = ThreadingHTTPServer((args.host, args.port), OTAHandler)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\nOTA 控制台已停止。")


if __name__ == "__main__":
    main()