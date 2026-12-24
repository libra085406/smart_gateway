<div align="center">

# SmartGateway

**基于 C / POSIX 的嵌入式 Linux 物联网边缘网关（MQTT · 蓝牙 SPP/串口 · HTTP OTA）**

![Language](https://img.shields.io/badge/Language-C%20%2F%20POSIX-2563EB?style=flat-square)
![Target](https://img.shields.io/badge/Target-NanoPi%20R76S%20%28ARM64%29%20%7C%20Debian%20x86__64-10B981?style=flat-square)
![OS](https://img.shields.io/badge/OS-Debian%20Trixie%20%2F%20Linux-F59E0B?style=flat-square)
![Protocol](https://img.shields.io/badge/Protocol-MQTT%20%7C%20BLE%20SPP%20%2F%20UART%20%7C%20HTTP%20OTA-8B5CF6?style=flat-square)
![MQTT Console](https://img.shields.io/badge/MQTT%20Console-FastAPI%20%2B%20WebSocket-0EA5E9?style=flat-square)
![OTA Console](https://img.shields.io/badge/OTA%20Console-Python%203%20Zero--Dep-06B6D4?style=flat-square)

[核心特性](#核心特性与解决的问题) · [系统架构](#系统架构与数据流) · [目录结构](#目录结构与五层分层) · [协议与实测报文](#通信协议与实测报文) · [硬件适配](#运行模式与硬件适配) · [快速上手](#快速上手) · [配套控制台与测试](#配套控制台与测试) · [已知边界](#工程取舍与已知边界)

</div>

---

## 项目简介

**SmartGateway** 是一套同时支持 **Debian x86_64 开发机调试** 与 **NanoPi R76S（ARM64）边缘部署** 的轻量级物联网网关项目。它运行在局域网服务端（Mosquitto MQTT / Web 监控台 / OTA 发布台）与底层低功耗节点（**STM32F103C8T6 + 热敏电阻模块 + LED + JDY-31 蓝牙 SPP / USB-TTL**）之间，负责将不具备 Wi-Fi/以太网能力的单片机接入 MQTT 消息总线，实现**异步双向协议转发**、**多进程异常自愈**以及**应用层 HTTP OTA 更新校验**。

> **设计动机**：底层采集与控制节点通常通过串口或蓝牙透传与外界通信。借助 Linux 网关的进程隔离与“一切皆文件”抽象，同一套 C 源码可在模拟文件、USB-TTL 有线串口和 `/dev/rfcomm0` 蓝牙虚拟串口之间切换，便于先在 x86_64 电脑端跑通全部链路，再交叉编译迁往 ARM64 开发板运行。

---

## 核心特性与解决的问题

| 维度 | 具体实现 | 解决的工程问题 |
| :--- | :--- | :--- |
| **三进程隔离与自愈** | `daemon` / `app` / `ota` 独立运行，`fork + execv + waitpid` 每 3 秒非阻塞巡检保活 | 避免业务崩溃影响升级与守护进程；子进程异常退出后自动回收僵尸并重新拉起 |
| **异步解耦管道** | 上下行独立双缓冲队列（读写双锁隔离）+ POSIX 消息队列线程池（5 worker） | 解决 MQTT 网络收发与 115200 波特率串口慢速写入（200 ms 写限速）的速率不匹配问题 |
| **统一设备抽象** | 基于 POSIX 文件描述符与 `isatty()` 自适应检测，串口配置与上层逻辑解耦 | 同一套代码兼容普通模拟文件、`/dev/ttyUSB0` 有线直连与 `/dev/rfcomm0` 蓝牙 SPP |
| **架构自适应构建** | `config.h` 按 `__aarch64__` 区分默认服务端 IP 与 `CLIENT_ID`，`Makefile` 支持命令行覆写 | 减少反复手改配置源码；支持电脑端与 R76S 使用不同 `CLIENT_ID` 避免相互踢线 |
| **可视化联调与 OTA** | 配套 FastAPI + WebSocket MQTT 监控台（`:8000`）与零依赖 Python OTA 发布台（`:8080`） | 无需同时开多个终端敲 `mosquitto_sub/pub`；支持 ARM64 ELF 校验、503 熔断、篡改演练与回滚 |

---

## 系统架构与数据流

### 1. 联调与部署拓扑

```mermaid
flowchart LR
    subgraph Host["服务端 (Debian 电脑 · 默认 192.168.10.100 或本机 127.0.0.1)"]
        MQTT["Mosquitto Broker<br/>TCP :1883"]
        WEB["MQTT Web 控制台<br/>FastAPI + WS · HTTP :8000"]
        OTA_WEB["OTA 发布控制台 (ota_server.py)<br/>HTTP :8080 · ELF校验 · 熔断 · 回滚"]
        WEB <--> MQTT
    end

    subgraph Edge["边缘网关 (Debian x86_64 开发机 / NanoPi R76S · 192.168.10.168)"]
        DM["gateway daemon<br/>后台守护 · 3s 巡检保活"]
        subgraph APP["gateway app (业务转发进程)"]
            MC["mqtt_client<br/>Paho 异步回调 (QoS 1)"]
            CODEC["msg_codec<br/>JSON ↔ 内部二进制"]
            BUF["双缓冲队列 + 线程池<br/>double_buf & mqueue"]
            BLE["ble_mesh + serial_port<br/>滑窗拆包 · 200ms 限速"]
            MC <--> CODEC <--> BUF <--> BLE
        end
        OTA["gateway ota<br/>版本比对 · libcurl · SHA1"]
        DM -. "fork / execv / waitpid" .-> APP
        DM -. "fork / execv / waitpid" .-> OTA
    end

    subgraph Node["下游单片机节点"]
        MCU["STM32F103C8T6 (115200 8N1)<br/>热敏电阻 ADC + LED · JDY-31 SPP"]
    end

    MQTT <== "MQTT JSON" ==> MC
    OTA_WEB <== "HTTP GET / Range" ==> OTA
    BLE <== "/dev/rfcomm0 (蓝牙) 或 /dev/ttyUSB0 (有线)" ==> MCU
```

### 2. 三进程职责划分

项目编译为单一可执行文件 `gateway`，启动时通过子命令分化为三个协作进程：

* **`gateway daemon`**（守护进程）：调用 `daemon(0, 1)` 后台化，使用 `dup2` 将 `stdout`/`stderr` 重定向至 `/tmp/gateway.log`，通过 `readlink("/proc/self/exe", ...)` 动态获取自身路径，每 3 秒通过 `waitpid(..., WNOHANG)` 巡检并拉起 `app` 与 `ota` 子进程；收到 `SIGTERM`/`SIGINT` 后联动停止子进程并回收 PCB。
* **`gateway app`**（业务进程）：维护北向 MQTT 连接（订阅 `remote_to_gateway`、发布 `gateway_to_remote`）和南向串口读线程，完成协议转换、粘包/半包滑窗重组与异步限速转发。
* **`gateway ota`**（升级进程）：定期拉取 `fileinfo.json` 比较三段版本号，发现高版本时通过 `libcurl` 流式下载至 `/tmp/gateway.update`，并使用 OpenSSL EVP 计算校验 SHA1。

---

## 目录结构与五层分层

源码采用**自底向上单向依赖**的分层设计，测试与服务端脚本独立存放：

```text
smart_gateway/
├── src/
│   ├── main.c                     # 统一入口（分发 app / ota / ota-once / daemon / version）
│   ├── config.h                   # 架构自适应配置（x86_64 / ARM64 默认 IP、串口与调试开关）
│   ├── base/                      # [L1 基础并发层] 与业务无关的通用组件
│   │   ├── utils.c / .h           #   单调时钟、字节数组 ↔ Hex 互转
│   │   ├── double_buf.c / .h      #   双缓冲队列（读写双锁隔离 + 切换索引）
│   │   └── thread_pool.c / .h     #   POSIX mqueue 任务队列 + pthread 工作线程池
│   ├── comm/                      # [L2 通信协议层] 协议编解码与底层 I/O 封装
│   │   ├── msg_codec.c / .h       #   内部二进制帧 ↔ JSON 双向编解码
│   │   ├── serial_port.c / .h     #   termios 串口底层配置（仅依赖文件描述符 fd）
│   │   ├── ble_mesh.c / .h        #   AT+MESH 封包、F1 DD 滑窗拆包与透传模式兼容
│   │   └── mqtt_client.c / .h     #   Paho MQTT 异步客户端封装与 QoS 1 收发
│   ├── gateway/                   # [L3 核心业务层] 南北向数据桥接
│   │   ├── device_bridge.c / .h   #   读线程、双缓冲调度与 200ms 写限速
│   │   └── gateway_app.c / .h     #   app 进程主循环与 SIGINT/SIGTERM 优雅退出
│   ├── ota/                       # [L4 在线升级层] 版本检测与下载校验
│   │   ├── http_client.c / .h     #   libcurl HTTP GET 与流式下载
│   │   └── ota_manager.c / .h     #   版本比对、OpenSSL EVP SHA1 校验与巡检
│   └── daemon/                    # [L5 进程守护层] 多进程生命周期管理
│       ├── subproc.c / .h         #   fork + execv 拉起、waitpid 回收与异常计数
│       └── daemon_main.c / .h     #   后台化、dup2 日志重定向与 3s 看门狗循环
├── mqtt_server/                   # 配套 MQTT Broker 与可视化监控台
│   ├── mosquitto.conf             #   Mosquitto 监听配置（0.0.0.0:1883）
│   ├── start.sh                   #   一键启动 mosquitto + FastAPI 控制台（退出自动清理）
│   ├── web_console.py             #   FastAPI + WebSocket + paho-mqtt 后端（默认 :8000）
│   ├── index.html                 #   暗色监控大屏（零外网 CDN，ADC 波形/LED 灯/日志筛选）
│   └── MQTT调试命令.txt            #   分机器角色速查手册与命令行调试示例
├── ota_server/                    # 配套局域网 OTA 发布控制台（纯 Python 3 零依赖）
│   ├── ota_server.py              #   Web UI、ARM64 ELF 校验、503 熔断、篡改演练与回滚
│   └── start.sh                   #   一键启动脚本（默认 :8080）
├── deploy/
│   └── smart-gateway.service      # systemd 服务单元（支持启动前从 /tmp/gateway.update 换包）
├── thirdparty/                    # 第三方源码（cJSON、rxi/log.c）
├── tests/                         # 01~16 递进式单元与集成测试及独立 Makefile
├── build/                         # 构建产物（按 build/x86_64 与 build/arm64 隔离，已忽略）
└── Makefile                       # 原生编译 / ARM64 交叉编译 / 推送部署 / 转发测试
```

---

## 通信协议与实测报文

### 1. MQTT 主题方向（QoS 1）

| 主题名（Topic） | 方向 | 发布方（pub） | 订阅方（sub） | 用途 |
| :--- | :--- | :--- | :--- | :--- |
| `remote_to_gateway` | 下行 | 远程端 / Web 控制台 | `gateway app` | 下发开关灯等控制指令 |
| `gateway_to_remote` | 上行 | `gateway app` | 远程端 / Web 控制台 | 上报 ADC 采样值与执行应答（ACK） |

> 速记口诀：`A_to_B` 即 A 负责发布，B 负责订阅。

### 2. 数据形态转换（基于真机实测抓包）

以目标短地址 `0088` 的 STM32 节点为例（热敏电阻定时上报间隔约 2 秒）：

| 环节 | 帧结构 | 真机实测示例 |
| :--- | :--- | :--- |
| **上行串口帧（9B）** | `F1 DD` + `len(1B)` + `src(2B)` + `dst(2B)` + `data(2B)` | `F1 DD 06 00 88 FF FF 09 4F` |
| **上行 MQTT JSON** | 节点地址与 12-bit ADC 采样值（Hex） | `{"conn_type":1,"id":"0088","msg":"094F"}`（十进制 `2383`，约 `1.92 V`） |
| **下行 MQTT JSON** | `01`=开灯，`00`=关灯，`02`=翻转 | `{"conn_type":1,"id":"0088","msg":"01"}` |
| **下行串口帧（13B）** | `"AT+MESH\0"(8B)` + `dst(2B)` + `cmd(1B)` + `"\r\n"(2B)` | `41 54 2B 4D 45 53 48 00 00 88 01 0D 0A` |
| **控制应答上行（9B）** | 执行动作后立即回传 `AC01` / `AC00` / `AC02` | `{"conn_type":1,"id":"0088","msg":"AC01"}` |
| **OTA 元数据 JSON** | 三段版本号 + 40 位小写 `sha1` | `{"major":3,"minor":0,"patch":1,"sha1":"a1b2..."}` |

### 3. 下游节点（STM32F103C8T6）约定

在 `GW_ENABLE_BLE_AT_INIT=0`（JDY-31 蓝牙 SPP 透传 / 直连串口）模式下，单片机通过 `115200 8N1` 与蓝牙模块通信：

* **接收下行**：识别帧头 `"AT+MESH\0"` 且目标地址匹配本机（`00 88`）或广播（`FF FF`），解析控制指令执行 LED 开关/翻转，并回传 `AC01` / `AC00` / `AC02`。
* **定时上行**：约每 2 秒将采集到的热敏电阻 12-bit ADC 值按 `F1 DD 06 00 88 FF FF <ADC高字节> <ADC低字节>` 发送至串口。

---

## 运行模式与硬件适配

`src/config.h` 默认根据 `__aarch64__` 宏区分环境，也可在 `Makefile` 编译时通过 `SERVER_IP=` / `DEV=` 临时覆写（改参数重编建议加 `-B`）：

| 模式 | 硬件连接 | 编译命令 | 默认/生效配置 |
| :--- | :--- | :--- | :--- |
| **1. 本机模拟文件** | 仅一台 Debian 开发机 | `make -B DEV=./gateway_serial` | `127.0.0.1` · `./gateway_serial` · `smart_gateway_x86` |
| **2. 本机蓝牙 SPP（默认）** | Debian 电脑蓝牙 + JDY-31 + STM32 | `make` | `127.0.0.1` · `/dev/rfcomm0` · `smart_gateway_x86` |
| **3. 本机 USB-TTL 有线** | Debian 电脑 + USB-TTL + STM32 | `make -B DEV=/dev/ttyUSB0` | `127.0.0.1` · `/dev/ttyUSB0` · `smart_gateway_x86` |
| **4. R76S 边缘无线（默认）** | NanoPi R76S 蓝牙 + JDY-31 + STM32 | `make arm64` | `192.168.10.100` · `/dev/rfcomm0` · `smart_gateway_r76s` |
| **5. BLE Mesh 组网** | R76S + USB-TTL + 2×JDY-24M | `config.h` 中 `GW_ENABLE_BLE_AT_INIT` 置 `1` | 启用 JDY-24M AT 自动升速与配网握手 |

> 若服务端电脑在局域网中的 IP 不是 `192.168.10.100`，编译 R76S 版本时传参覆盖即可：`make -B arm64 SERVER_IP=<电脑局域网IP>`。

### 蓝牙 SPP 绑定步骤（JDY-31）

1. **初次配置 JDY-31**（用 USB-TTL 连接，保持模块未连接闪烁状态，串口助手选 `9600` 并勾选发送新行 `\r\n`）：
   * 接线：电平跳线帽置于 `3V3`，`5V -> VCC`、`GND -> GND`、`TXD ↔ RXD` 交叉连接。
   * 指令：
     ```text
     AT+BAUD8      # 升速至 115200 对齐网关与 STM32
     AT+ENLOG0     # 关闭蓝牙连接/断开提示字符，避免污染二进制帧
     AT+RESET      # 复位生效
     ```
2. **接入 STM32**：断开 USB-TTL，将 JDY-31 接至 STM32 对应串口（`5V -> VCC`、`GND -> GND`、`TX/RX` 交叉）。
3. **在运行 `./gateway` 的那台主机上绑定 `/dev/rfcomm0`**（Debian 笔记本与 R76S 命令一致，开机后通常只需绑定一次）：
   ```bash
   # 配对并信任 JDY-31-SPP（常见默认配对码 1234）
   bluetoothctl
   > scan on
   > pair AA:BB:CC:DD:EE:FF      # 替换为扫描到的实际 MAC 地址
   > trust AA:BB:CC:DD:EE:FF
   > quit

   # 映射为 /dev/rfcomm0 并放开读写权限（如需免 sudo 可配合 chmod 666）
   sudo rfcomm bind 0 AA:BB:CC:DD:EE:FF 1 && sudo chmod 666 /dev/rfcomm0
   ls -l /dev/rfcomm0
   ```
   > 切换连接主机（例如从电脑调试切回 R76S）前，需先停掉正在占用 `/dev/rfcomm0` 的网关进程，确认 JDY-31 指示灯恢复闪烁；必要时执行 `sudo rfcomm release 0`。

---

## 快速上手

### 1. 安装依赖

```bash
# C 网关编译与运行依赖（Debian 开发机与 R76S 均适用）
sudo apt update
sudo apt install -y build-essential git libpaho-mqtt-dev libcurl4-openssl-dev libssl-dev

# 服务端依赖（Mosquitto + MQTT Web 控制台）
sudo apt install -y mosquitto mosquitto-clients \
  python3-fastapi python3-uvicorn python3-paho-mqtt python3-websockets

# 将当前用户加入 dialout 组（重新登录后免 sudo 读写 /dev/ttyUSB0）
sudo usermod -aG dialout $USER

# 可选：在 Debian x86_64 开发机配置 ARM64 交叉编译环境
sudo dpkg --add-architecture arm64 && sudo apt update
sudo apt install -y gcc-aarch64-linux-gnu \
  libpaho-mqtt-dev:arm64 libcurl4-openssl-dev:arm64 libssl-dev:arm64
```

### 2. 克隆与编译

```bash
git clone [https://github.com/libra085406/smart_gateway.git](https://github.com/libra085406/smart_gateway.git)
cd smart_gateway

# 本机原生编译（输出 build/x86_64/gateway）
make && ./build/x86_64/gateway version

# 交叉编译 R76S ARM64 版本（输出 build/arm64/gateway）
make arm64 && file build/arm64/gateway
```

### 3. 启动服务端（Debian 电脑）

```bash
# 终端 1：启动 Mosquitto (:1883) + MQTT 可视化大屏 (:8000)
cd mqtt_server && chmod +x start.sh && ./start.sh

# 终端 2（测 OTA 时启动）：启动零依赖 OTA 发布控制台 (:8080)
cd ota_server && chmod +x start.sh && ./start.sh
```

浏览器打开 `http://127.0.0.1:8000`（MQTT 控制台，页面右上角带快捷跳转至 `:8080` OTA 控制台）。

### 4. 启动网关端（先本机验证，再迁往 R76S）

**A. 在 Debian 电脑本机联调（服务端与网关同机）：**

```bash
# 确认 /dev/rfcomm0 已绑定且未被其他主机占用
./build/x86_64/gateway app
```

此时 JDY-31 指示灯由闪烁变为常亮，网页控制台每约 2 秒刷新一次 ADC 数值和波形，点击“开灯 / 关灯 / 翻转”即可观察 STM32 响应与 `AC01/AC00/AC02` 回执。验证完成后按 `Ctrl+C` 优雅退出释放蓝牙。

**B. 跨机部署至 NanoPi R76S（电脑跑服务端，R76S 跑网关）：**

```bash
# 1. 在电脑端按实际局域网 IP 编译并推送至 R76S（默认 pi@192.168.10.168:~/smart_gateway/gateway）
make -B deploy-arm64 SERVER_IP=<电脑局域网IP>

# 2. 登录 R76S 确认配置与蓝牙后先跑前台 app 验收，再切后台 daemon
ssh pi@192.168.10.168
chmod +x ~/smart_gateway/gateway
strings ~/smart_gateway/gateway | grep -E "rfcomm|1883|8080"
sudo ~/smart_gateway/gateway app

# 3. 前台确认链路正常后按 Ctrl+C 退出，启动后台守护模式
sudo ~/smart_gateway/gateway daemon
ps -ef | grep '[g]ateway'
tail -f /tmp/gateway.log
```

---

## 配套控制台与测试

### 1. MQTT 监控控制台（`mqtt_server/`）

* 使用 `mosquitto.conf` 显式监听 `0.0.0.0:1883`，方便 R76S 通过局域网接入。
* `./start.sh` 检测到 `1883` 未占用时自动在后台拉起 `mosquitto`，前台运行 FastAPI + WebSocket（`0.0.0.0:8000`），按 `Ctrl+C` 一并回收。
* 前端为单文件原生 HTML/CSS/Canvas（无外网 CDN 依赖），支持热敏电阻 ADC 波形、分压估算、LED 虚拟状态灯、自定义 HEX 指令下发及上下行报文筛选。

### 2. OTA 发布控制台（`ota_server/`）

* 纯 Python 3 标准库实现，默认监听 `0.0.0.0:8080`。
* 支持上传固件的 **ARM64 ELF Header 校验**、自动计算 SHA1/SHA256、历史版本归档与原子回滚，以及 **HTTP 503 熔断开关**、**SHA1 篡改注入**、**Range 206 断点续传**等演练功能。
* 快速验收流程：将 `src/config.h` 的 `GW_VERSION_PATCH` 改为 `1` -> `make -B arm64` -> 上传 `build/arm64/gateway` 发布 -> 在 R76S 执行 `ota-once` 后校验 `/tmp/gateway.update` 的 `sha1sum` 和 `version`。

### 3. 分阶段测试套件（`tests/`）

`tests/` 目录下按模块依赖顺序提供 16 个测试程序，由 `tests/Makefile` 统一管理：

* **`01` ~ `10`**：基础与并发原语单测（`log`、`cJSON`、`utils`、`msg_codec`、`mqtt_client`、线程/互斥锁/消息队列、`thread_pool`、`double_buf`）。
* **`11_test_device_bridge.c`**：纯文件模拟，仅验证桥接层骨架与 MQTT 通道。
* **`12_test_ble_mesh.c`**：挂载蓝牙协议钩子，通过命令行参数传入 `/dev/rfcomm0` 或模拟文件。
* **`13_test_gateway_app.c`**：验证完整 `gateway_app_run()` 启动与 `SIGINT`/`SIGTERM` 优雅退出。
* **`14_test_http_client.c` / `15_test_ota_manager.c`**：验证 HTTP 下载与 OTA 版本管理逻辑。
* **`16_test_daemon.c`**：全模块守护联调（对应 `daemon_test` / `daemon_test_stop`），验证一父两子后台运行、子进程 `kill -9` 后 3 秒自动回收拉起，以及父进程收到 `SIGTERM` 后的联动优雅退出。

> 根目录可直接转发执行子测试，例如 `make test-gateway_app`、`make test-daemon_test`、`make test-daemon_test_stop`。

---

## 生产部署参考（systemd）

`deploy/smart-gateway.service` 默认指向 `/usr/local/bin/gateway`，并在每次启动前检查 `/tmp/gateway.update`，先备份旧版为 `.old` 再替换新版。如需走 systemd 托管，推送时需覆盖目标目录与用户：

```bash
make -B deploy-arm64 PEER=root@192.168.10.168 REMOTE_DIR=/usr/local/bin SERVER_IP=<电脑局域网IP>
sudo cp deploy/smart-gateway.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now smart-gateway.service
sudo systemctl status smart-gateway.service
```

---

## 常用命令速查

| 命令 | 说明 |
| :--- | :--- |
| `make` | 本机原生编译（默认 `127.0.0.1` + `/dev/rfcomm0`） |
| `make -B DEV=./gateway_serial` | 本机强制重编并切换为模拟文件模式 |
| `make -B DEV=/dev/ttyUSB0` | 本机强制重编并切换为 USB-TTL 有线串口 |
| `make arm64` | 交叉编译 R76S ARM64 版（默认 `192.168.10.100` + `/dev/rfcomm0`） |
| `make -B arm64 SERVER_IP=<电脑IP>` | 交叉编译 R76S 版并指定服务端电脑 IP |
| `make deploy-arm64` | 编译并推送至 `pi@192.168.10.168:~/smart_gateway/gateway` |
| `make test-gateway_app` | 转发运行 `tests/Makefile` 中的 `gateway_app` 联调测试 |
| `make test-daemon_test` | 编译并后台启动 `16_test_daemon.c` 全模块守护测试 |
| `make test-daemon_test_stop` | 发送 `SIGTERM` 优雅停止守护测试并清理二进制 |
| `./mqtt_server/start.sh` | 一键启动 Mosquitto (`:1883`) 与 MQTT 监控台 (`:8000`) |
| `./ota_server/start.sh [port]` | 启动零依赖 OTA 发布控制台（默认 `:8080`） |
| `make clean` | 清理 `build/` 与 `build-arm64/` |

---

## 工程取舍与已知边界

* **调试安全保护**：`src/config.h` 中 `GW_ENABLE_REBOOT` 默认设为 `0`，子进程连续异常退出超过 10 次时会重置计数并继续重试，防止开发机联调时误触发整机重启。
* **临时目录存放**：`/tmp/gateway.log` 与 `/tmp/gateway.update` 位于内存盘，重启会丢失；若开启自动重启升级，需迁至持久化目录（如 `/var/log/`、`/root/`）。
* **单主机蓝牙限制**：JDY-31 为经典蓝牙 SPP 透传模块，同一时刻通常只能维持一条主机连接，在电脑与 R76S 间切换调试前需先释放当前占用方。
* **局域网调试鉴权**：`mosquitto.conf` 默认 `allow_anonymous true` 且 Web 控制台无登录鉴权，仅适用于信任的局域网联调环境。
* **后续可改进项**：`subproc_stop()` 目前在发 `SIGTERM` 后阻塞 `waitpid`，可增加超时后补发 `SIGKILL` 的兜底逻辑；`fail_count` 可记录上次拉起时间，子进程稳定运行一段时间后自动清零错误计数。