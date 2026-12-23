<div align="center">

# SmartGateway

**面向边缘节点的高可靠多协议物联网网关 & 端云一体化 OTA 发布中心**

![Language](https://img.shields.io/badge/Language-C11%20%2F%20POSIX-2563EB?style=flat-square)
![Target](https://img.shields.io/badge/Target-NanoPi%20R76S%20%28RK3576%20ARM64%29%20%7C%20Debian%20x86__64-10B981?style=flat-square)
![OS](https://img.shields.io/badge/OS-Debian%2013%20Trixie-F59E0B?style=flat-square)
![Protocol](https://img.shields.io/badge/Protocol-MQTT%20%7C%20BLE%20%2F%20SPP%20%7C%20HTTP%20OTA-8B5CF6?style=flat-square)
![Console](https://img.shields.io/badge/OTA%20Console-Python%203%20Zero--Dep-06B6D4?style=flat-square)

[核心特性](#核心工程特性) · [系统架构](#系统架构与数据流) · [目录分层](#工程目录与五层分层) · [协议规范](#通信协议与数据形态) · [硬件适配](#运行模式与硬件适配) · [快速上手](#快速上手) · [OTA 控制台](#配套-ota-发布控制台)

</div>

---

## 项目简介

**SmartGateway** 是一套同时支持 **Debian x86_64 本地联调** 与 **NanoPi R76S（ARM64）边缘部署** 的轻量级物联网网关解决方案。它位于局域网服务端（Mosquitto MQTT / OTA 发布中心）与底层低功耗终端（**STM32F103C8T6 + JDY-31 蓝牙 SPP / USB-TTL / JDY-24M BLE Mesh**）之间，负责将不具备直连 IP 网络能力的终端设备接入 MQTT 消息总线，实现**高并发双向协议路由**、**多进程故障自愈**以及**全链路应用层 OTA 在线升级**。

> **设计动机**：在智能家居与工业边缘场景中，末端传感器与控制器受限于功耗与成本，通常采用蓝牙或串口通信而非 Wi-Fi。通过边缘网关收敛所有底层终端，既能大幅降低终端功耗与路由器负载，又能借助 Linux 的进程隔离与“一切皆文件”抽象，在不改动业务代码的前提下实现从本机开发调试到 ARM64 无线真机的平滑迁移。

---

## 核心工程特性

| 维度 | 核心设计 | 解决的工程问题 |
| :--- | :--- | :--- |
| **进程级高可用** | `daemon` / `app` / `ota` 三进程独立运行，`fork + execv + waitpid` 3 秒巡检保活 | 隔离业务与升级通道；异常崩溃自动拉起，不拖垮运维与远程升级 |
| **异步并发管道** | 上下行独立双缓冲队列（读写双锁隔离）+ POSIX 消息队列线程池 + 毒丸安全退出 | 削峰填谷，解耦高速 MQTT 网络收发与慢速串口写入（严格 200 ms 限速） |
| **通用设备抽象** | 基于 POSIX 文件接口与 `isatty()` 自适应检测，串口驱动仅依赖 `fd` 解耦 | 无缝兼容普通文件模拟、`/dev/ttyUSB0` 有线直连与 `/dev/rfcomm0` 无线蓝牙映射 |
| **架构自适应构建** | `config.h` 按 `__aarch64__` 自动区分环境与 `CLIENT_ID`，`Makefile` 支持命令行参数覆盖 | 免手动反复修改配置源码，支持 x86 本机与 R76S 同时在线联调且互不踢线 |
| **端云安全 OTA** | 客户端 `libcurl` + OpenSSL EVP SHA1 校验；配套零依赖 Web 发布控制台 | 支持 ARM64 ELF 架构强校验、503 紧急熔断、SHA1 篡改演练、断点续传与原子回滚 |

---

## 系统架构与数据流

### 1. 总体拓扑架构

```mermaid
flowchart LR
    subgraph Host["服务端 (Debian 本地调试 或 局域网 192.168.10.168)"]
        MQTT["Mosquitto Broker<br/>TCP :1883"]
        OTA_WEB["OTA Web 控制台 (ota_server.py)<br/>HTTP :8080 · ELF校验 · 熔断 · 回滚"]
    end

    subgraph Edge["边缘网关 (Debian x86_64 开发机 / NanoPi R76S ARM64)"]
        DM["gateway daemon<br/>后台守护 · 3s 巡检保活"]
        subgraph APP["gateway app (核心路由进程)"]
            MC["mqtt_client<br/>Paho 异步回调"]
            CODEC["msg_codec<br/>JSON ↔ 内部二进制"]
            BUF["双缓冲队列 + 线程池<br/>double_buf & mqueue"]
            BLE["ble_mesh + serial_port<br/>滑窗拆包 · 200ms 限速"]
            MC <--> CODEC <--> BUF <--> BLE
        end
        OTA["gateway ota<br/>版本比对 · libcurl · SHA1"]
        DM -. "fork / waitpid" .-> APP
        DM -. "fork / waitpid" .-> OTA
    end

    subgraph Node["离线下游终端"]
        MCU["STM32F103C8T6 (115200 8N1)<br/>USB-TTL 有线 / JDY-31 无线蓝牙 SPP"]
    end

    MQTT <== "MQTT JSON" ==> MC
    OTA_WEB <== "HTTP GET / Range" ==> OTA
    BLE <== "/dev/rfcomm0 (无线蓝牙) 或 /dev/ttyUSB0 (有线)" ==> MCU
```

### 2. 三进程职责划分

项目编译为单一可执行文件 `gateway`，运行时通过子命令分化为三个协作进程：

* **`gateway daemon`**（守护进程）：后台化运行并通过 `dup2` 重定向日志至 `/tmp/gateway.log`，通过 `/proc/self/exe` 动态定位自身路径，每 3 秒非阻塞巡检并保活 `app` 与 `ota` 子进程。
* **`gateway app`**（业务进程）：常驻维护北向 MQTT 连接与南向串口读线程，完成协议转换、粘包/半包重组与异步限速转发。
* **`gateway ota`**（升级进程）：定时向服务端拉取版本元数据，发现高版本时流式下载固件并执行 SHA1 完整性校验，校验失败自动删除损坏包。

---

## 工程目录与五层分层

源码采用**自底向上单向依赖**的五层架构，所有模块统一使用相对路径引用头文件，函数前缀与文件名严格一致：

```text
smart_gateway/
├── src/
│   ├── main.c                     # 统一入口（分发 app / daemon / ota / ota-once / version）
│   ├── config.h                   # 架构自适应配置中心（x86_64 / ARM64 默认环境与特性开关）
│   ├── base/                      # [L1 基础并发层] 与业务解耦的通用基础设施
│   │   ├── utils.c / .h           #   CLOCK_MONOTONIC 单调时钟、字节数组 ↔ Hex 安全互转
│   │   ├── double_buf.c / .h      #   双缓冲队列（读写独立互斥锁 + 固定锁序零拷贝切索引）
│   │   └── thread_pool.c / .h     #   POSIX mqueue 任务队列 + pthread 工作线程池
│   ├── comm/                      # [L2 通信协议层] 纯协议编解码与底层 I/O 封装
│   │   ├── msg_codec.c / .h       #   内部二进制帧 ↔ JSON 双向编解码
│   │   ├── serial_port.c / .h     #   termios 串口底层配置（仅依赖文件描述符 fd）
│   │   ├── ble_mesh.c / .h        #   蓝牙封包、滑窗拆包与多模式硬件初始化兼容
│   │   └── mqtt_client.c / .h     #   Paho MQTT 客户端封装、线程安全发布与回调安全补 '\0'
│   ├── gateway/                   # [L3 核心业务层] 编排 L1 与 L2 的消息路由引擎
│   │   ├── device_bridge.c / .h   #   串口读线程、上下行双缓冲桥接与 200ms 写限速锁
│   │   └── gateway_app.c / .h     #   app 进程主循环与 SIGINT/SIGTERM 优雅退出
│   ├── ota/                       # [L4 在线升级层] 远程版本检测与安全校验
│   │   ├── http_client.c / .h     #   libcurl HTTP GET 与流式下载（严格拦截 4xx/5xx）
│   │   └── ota_manager.c / .h     #   三段版本比对、OpenSSL EVP SHA1 校验与定时巡检
│   └── daemon/                    # [L5 进程守护层] 多进程生命周期管理
│       ├── subproc.c / .h         #   子进程拉起、状态回收与异常退出计数
│       └── daemon_main.c / .h     #   daemon() 后台化、dup2 日志重定向与定时巡检
├── ota_server/                    # 配套局域网 OTA Web 发布控制台（纯 Python 3 零依赖）
│   ├── ota_server.py              #   Web UI、ARM64 ELF 校验、熔断开关、故障演练与回滚
│   └── start.sh                   #   一键启动脚本（默认端口 8080）
├── deploy/
│   └── smart-gateway.service      # Debian 13 systemd 服务单元（支持重启前原子换包）
├── thirdparty/                    # 第三方源码库（cJSON、rxi/log.c）
├── tests/                         # 各模块独立单元测试
├── build/                         # 构建输出目录（自动按 build/x86_64 与 build/arm64 隔离）
└── Makefile                       # 原生编译 / ARM64 交叉编译 / 命令行参数覆盖 / 一键推送
```

---

## 通信协议与数据形态

以下行控制为例——向地址为 `0088` 的节点发送负载 `"ABC"`（Hex `414243`），数据在链路中经历三次形态转换（上行上报为完全逆过程）：

| 协议层级 | 帧结构 | 实际数据示例 |
| :--- | :--- | :--- |
| **1. 北向 MQTT JSON** | `conn_type` (1=BLE) + Hex 格式的 `id` 与 `msg` | `{"conn_type":1,"id":"0088","msg":"414243"}` |
| **2. 网关内部二进制** | `[type 1B][id_len 1B][msg_len 1B][id][msg]` | `01 02 03 00 88 41 42 43` |
| **3. 南向下行串口帧** | `"AT+MESH\0"(8B)` + `dst(2B)` + `msg(≤12B)` + `"\r\n"` | `41 54 2B 4D 45 53 48 00 00 88 41 42 43 0D 0A` |
| **4. 南向上行串口帧** | `F1 DD` + `len(1B)` + `src(2B)` + `dst(2B)` + `msg` | `F1 DD 07 00 88 FF FF 41 42 43` |
| **OTA 元数据 JSON** | `major` / `minor` / `patch` + 40 位小写 `sha1` | `{"major":3,"minor":0,"patch":1,"sha1":"a1b2..."}` |

### 下游节点（STM32F103C8T6）协议约定

在 `GW_ENABLE_BLE_AT_INIT=0`（串口直连与 JDY-31 蓝牙 SPP 透传）模式下，C8T6 仅需配置 `USART1`（`PA9`/`PA10`，`115200 8N1`）并实现两段逻辑，即可与有线及无线模式完全兼容：

* **接收下行帧**：检测前 8 字节为 `"AT+MESH\0"` 且目标地址匹配本机（如 `00 88`）或广播地址（`FF FF`），提取第 10 字节起的载荷执行控制动作（如控制板载 `PC13` LED 亮灭）。
* **发送上行帧**：定时或触发上报时，按 `F1 DD <len> <src 2B> <dst 2B> <payload>` 发送原始字节流（例如上报 1 字节状态：`F1 DD 05 00 88 FF FF 01`）。

---

## 运行模式与硬件适配

`src/config.h` 已通过 `#ifdef __aarch64__` 自动隔离开发机与目标板的默认参数，并支持通过 `Makefile` 命令行参数（`DEV=`、`SERVER_IP=`）在编译期临时覆写，**无需反复修改源码即可在多种模式间切换**（带参数覆盖时加 `-B` 强制重编）：

| 模式 | 硬件链路 | 编译命令 | 自动生效的配置 |
| :--- | :--- | :--- | :--- |
| **1. 无硬件纯软件模拟** | 仅一台 Debian 开发机 | `make -B DEV=/tmp/gateway_serial` | `127.0.0.1` · `/tmp/gateway_serial` · `smart_gateway_x86` |
| **2. 本机有线直连（联调首选）** | Debian 笔记本 + USB-TTL + STM32 | `make` | `127.0.0.1` · `/dev/ttyUSB0` · `smart_gateway_x86` |
| **3. 本机蓝牙 SPP 无线** | Debian 笔记本内置蓝牙 + JDY-31 + STM32 | `make -B DEV=/dev/rfcomm0` | `127.0.0.1` · `/dev/rfcomm0` · `smart_gateway_x86` |
| **4. R76S 蓝牙 SPP 无线（生产）** | NanoPi R76S 内置蓝牙 + JDY-31 + STM32 | `make arm64` | `192.168.10.168` · `/dev/rfcomm0` · `smart_gateway_r76s` |
| **5. BLE Mesh 多节点组网** | R76S + USB-TTL + 2×JDY-24M + STM32 | 将 `config.h` 中 `GW_ENABLE_BLE_AT_INIT` 置 `1` 后编译 | `DEV=/dev/ttyUSB0`，启用 AT 自动升速与配网 |

> 若 R76S 需要连接局域网内其他电脑上的 MQTT/OTA 服务，编译时直接指定 `SERVER_IP` 即可，例如：`make -B arm64 SERVER_IP=192.168.10.100`。

### 蓝牙 SPP 无线链路配置（JDY-31 + Debian 笔记本 / R76S）

建议**先用 USB-TTL 有线跑通 C8T6 收发，再切换为 JDY-31 无线透传**。以下无线挂载步骤在 Debian 笔记本与 R76S 上完全一致：

1. **初次配置 JDY-31 参数（使用 USB-TTL，需保持模块未连接、指示灯闪烁状态）**：
   * **接线**：跳线帽短接 **`3V3`**（串口电平匹配），`5V -> VCC`（JDY-31 供电范围 3.6V~6V）、`GND -> GND`、`TXD ↔ RXD` 交叉连接。
   * **AT 指令**：串口助手选 `9600` 波特率并勾选发送新行（`\r\n`），依次发送：
     ```text
     AT+BAUD8      # 升速至 115200 对齐网关与 STM32 串口配置
     AT+ENLOG0     # 关闭蓝牙连接/断开状态提示，防止污染二进制数据帧
     AT+RESET      # 复位生效
     ```
2. **连接 STM32F103C8T6**：拔掉 USB-TTL，将 JDY-31 接至 STM32（`5V -> VCC`、`GND -> GND`、`PA9(TX) -> RXD`、`PA10(RX) -> TXD`）。
3. **在 Debian 笔记本或 R76S 映射虚拟串口 `/dev/rfcomm0`**：
   ```bash
   # 1. 配对并信任 JDY-31-SPP（默认配对码 1234）
   bluetoothctl
   > scan on
   > pair AA:BB:CC:DD:EE:FF      # 替换为扫描到的 JDY-31 实际 MAC 地址
   > trust AA:BB:CC:DD:EE:FF
   > quit

   # 2. 绑定为标准 Linux TTY 串口设备文件
   sudo rfcomm bind 0 AA:BB:CC:DD:EE:FF 1
   ls -l /dev/rfcomm0
   ```

---

## 快速上手

### 1. 安装依赖与串口权限

```bash
# 编译与运行核心依赖（Debian 13 主机与 NanoPi R76S 均适用）
sudo apt update
sudo apt install -y build-essential git libpaho-mqtt-dev libcurl4-openssl-dev libssl-dev

# 本地/服务端安装 Mosquitto Broker 与测试客户端
sudo apt install -y mosquitto mosquitto-clients

# 将当前用户加入 dialout 组，免 sudo 读写 /dev/ttyUSB0 与 /dev/rfcomm0（重新登录后生效）
sudo usermod -aG dialout $USER

# 可选：在 Debian x86_64 开发机开启 ARM64 交叉编译（直接为 R76S 出包）
sudo dpkg --add-architecture arm64 && sudo apt update
sudo apt install -y gcc-aarch64-linux-gnu \
  libpaho-mqtt-dev:arm64 libcurl4-openssl-dev:arm64 libssl-dev:arm64
```

### 2. 编译构建

```bash
git clone [https://github.com/libra085406/smart_gateway.git](https://github.com/libra085406/smart_gateway.git)
cd smart_gateway

# 本机原生编译（默认 127.0.0.1 + /dev/ttyUSB0，输出 build/x86_64/gateway）
make && ./build/x86_64/gateway version

# 在 x86_64 开发机一键交叉编译 R76S ARM64 固件（默认 192.168.10.168 + /dev/rfcomm0）
make arm64 && file build/arm64/gateway
```

### 3. 渐进式联调验证

#### 阶段 A：本机无硬件模拟闭环
```bash
# 1. 编译文件模拟版本（无需修改 config.h）
make -B DEV=/tmp/gateway_serial

# 2. 分别在不同终端启动 Broker、订阅端与网关
mosquitto -p 1883 -v
mosquitto_sub -h 127.0.0.1 -p 1883 -t "gateway_to_remote" -v
./build/x86_64/gateway app

# 3. 模拟上行上报与下行控制
printf '\xf1\xdd\x07\x00\x88\xff\xff\x41\x42\x43' >> /tmp/gateway_serial
mosquitto_pub -h 127.0.0.1 -p 1883 -t "remote_to_gateway" -m '{"conn_type":1,"id":"0088","msg":"414243"}'
xxd /tmp/gateway_serial
```

#### 阶段 B：本机 USB-TTL 有线直连 STM32（默认配置）
```bash
# 1. 插上 USB-TTL（交叉接 C8T6 PA9/PA10/GND）并确认设备号
ls /dev/ttyUSB0

# 2. 默认原生编译并启动网关（自动使用 127.0.0.1 + /dev/ttyUSB0）
make -B && ./build/x86_64/gateway app

# 3. 验证上行上报与下行控制板载 LED
mosquitto_sub -h 127.0.0.1 -p 1883 -t "gateway_to_remote" -v
mosquitto_pub -h 127.0.0.1 -p 1883 -t "remote_to_gateway" -m '{"conn_type":1,"id":"0088","msg":"01"}'
```

#### 阶段 C：切换蓝牙 SPP 无线透传（本机或 R76S）
```bash
# 确认 JDY-31 已绑定至 /dev/rfcomm0 后：
# 本机 Debian 笔记本测试无线：
make -B DEV=/dev/rfcomm0 && ./build/x86_64/gateway app

# 迁移至 NanoPi R76S（默认推送至 root@192.168.10.168:/usr/local/bin/gateway）：
make deploy-arm64
```

---

## 配套 OTA 发布控制台

项目内置零依赖 Python Web 发布中心，可在开发机或 R76S（`192.168.10.168`）上直接启动：

```bash
./ota_server/start.sh          # 默认监听 0.0.0.0:8080，支持传参指定端口如 ./ota_server/start.sh 8090
```

浏览器访问 `http://127.0.0.1:8080`（或在局域网访问 `http://192.168.10.168:8080`）即可使用以下能力：

* **ARM64 ELF 架构强校验**：自动解析上传文件的 ELF Header，严格拦截误传的 `x86_64` / `ARM32` 或脚本文件。
* **发布与一键回滚**：自动计算 SHA1 / SHA256、归档历史版本，回滚采用临时文件原子替换防止设备读到半截包。
* **安全与韧性演练**：内置 **紧急熔断开关（返回 HTTP 503）**、**SHA1 篡改故障注入**、**HTTP Range 206 断点续传** 及设备接入状态看板。

**R76S 端一键验收流程**：

```bash
# 1. 开发机将旧版 (3.0.0) 交叉编译并推送至 R76S (默认 root@192.168.10.168)
make deploy-arm64

# 2. 将 src/config.h 中的 GW_VERSION_PATCH 改为 1，执行 make arm64 并将 build/arm64/gateway 拖入控制台发布
# 3. 在 R76S 触发单次升级检测并校验产物
/usr/local/bin/gateway ota-once
sha1sum /tmp/gateway.update && chmod +x /tmp/gateway.update && /tmp/gateway.update version
```

---

## 生产部署（systemd）

`deploy/smart-gateway.service` 在每次服务启动前通过 `ExecStartPre` 自动检测 `/tmp/gateway.update`，先备份旧版为 `/usr/local/bin/gateway.old`，再原子替换新版并赋予执行权限：

```bash
sudo cp deploy/smart-gateway.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now smart-gateway.service
sudo systemctl status smart-gateway.service
```

---

## 常用命令速查

| 命令 | 说明 |
| :--- | :--- |
| `make` | 本机原生编译（默认 `127.0.0.1` + `/dev/ttyUSB0`，输出 `build/x86_64/gateway`） |
| `make -B DEV=/dev/rfcomm0` | 本机强制重编并切换为板载蓝牙虚拟串口 |
| `make -B DEV=/tmp/gateway_serial` | 本机强制重编并切换为无硬件文件模拟模式 |
| `make arm64` | 交叉编译 R76S ARM64 固件（默认 `192.168.10.168` + `/dev/rfcomm0`） |
| `make -B arm64 SERVER_IP=192.168.10.100` | 交叉编译 R76S 固件并指定局域网其他电脑作为 MQTT/OTA 服务端 |
| `make deploy-arm64` | 交叉编译并一键推送 ARM64 固件至 R76S（`root@192.168.10.168:/usr/local/bin/gateway`） |
| `make test_double_buf` | 编译并运行 `tests/` 下的指定单元测试（替换为对应测试名） |
| `./ota_server/start.sh [port]` | 启动局域网 OTA Web 发布控制台（默认 8080） |
| `/usr/local/bin/gateway daemon` | 启动后台守护模式（同时保活 `app` 与 `ota` 子进程） |
| `/usr/local/bin/gateway ota-once` | 立即触发一次远程版本检查、下载与 SHA1 校验 |
| `make clean` | 彻底清理所有架构的构建产物 |