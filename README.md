<div align="center">

# SmartGateway

**面向边缘节点的高可靠多协议物联网网关 & 端云一体化 OTA 发布中心**

![Language](https://img.shields.io/badge/Language-C11%20%2F%20POSIX-2563EB?style=flat-square)
![Target](https://img.shields.io/badge/Target-NanoPi%20R76S%20%28RK3576%20ARM64%29-10B981?style=flat-square)
![OS](https://img.shields.io/badge/OS-Debian%2013%20Trixie-F59E0B?style=flat-square)
![Protocol](https://img.shields.io/badge/Protocol-MQTT%20%7C%20BLE%20%2F%20SPP%20%7C%20HTTP%20OTA-8B5CF6?style=flat-square)
![Console](https://img.shields.io/badge/OTA%20Console-Python%203%20Zero--Dep-06B6D4?style=flat-square)

[核心特性](#核心工程特性) · [系统架构](#系统架构与数据流) · [目录分层](#工程目录与五层分层) · [协议规范](#通信协议与数据形态) · [硬件适配](#运行模式与硬件适配) · [快速上手](#快速上手) · [OTA 控制台](#配套-ota-发布控制台)

</div>

---

## 项目简介

**SmartGateway** 是一套运行在 ARM64 边缘设备（NanoPi R76S）上的轻量级物联网网关解决方案。它位于局域网/云端服务与底层低功耗终端（**STM32F103C8T6 + JDY-31 蓝牙 SPP / JDY-24M BLE Mesh**）之间，负责将不具备直连 IP 网络能力的终端设备接入 MQTT 消息总线，实现**高并发双向协议路由**、**多进程故障自愈**以及**全链路应用层 OTA 在线升级**。

> **设计动机**：在智能家居与工业边缘场景中，末端传感器与控制器受限于功耗与成本，通常采用蓝牙或串口通信而非 Wi-Fi。通过边缘网关收敛所有底层终端，既能大幅降低终端功耗与路由器负载，又能借助操作系统的进程隔离与文件系统抽象，获得远高于纯 MCU 方案的稳定性与可运维性。

---

## 核心工程特性

| 维度 | 核心设计 | 解决的工程问题 |
| :--- | :--- | :--- |
| **进程级高可用** | `daemon` / `app` / `ota` 三进程独立运行，`fork + execv + waitpid` 3 秒巡检保活 | 隔离业务与升级通道；异常崩溃自动拉起，不拖垮运维与远程升级 |
| **异步并发管道** | 上下行独立双缓冲队列（读写双锁隔离）+ POSIX 消息队列线程池 + 毒丸安全退出 | 削峰填谷，解耦高速 MQTT 网络收发与慢速串口写入（严格 200 ms 限速） |
| **通用设备抽象** | 基于 POSIX 文件接口与 `isatty()` 自适应检测，串口驱动仅依赖 `fd` 解耦 | 无缝兼容普通文件模拟、`/dev/ttyUSB0` 有线直连与 `/dev/rfcomm0` 无线蓝牙映射 |
| **端云安全 OTA** | 客户端 `libcurl` + OpenSSL EVP SHA1 校验；配套零依赖 Web 发布控制台 | 支持 ARM64 ELF 架构强校验、503 紧急熔断、SHA1 篡改演练、断点续传与原子回滚 |
| **现代构建与部署** | 模块间统一相对路径，`Makefile` 支持 `x86_64` / `arm64` 隔离构建 + `systemd` 原子换包 | 开发机一键交叉编译推送，服务重启前自动备份旧版并平滑切换新固件 |

---

## 系统架构与数据流

### 1. 总体拓扑架构

```mermaid
flowchart LR
    subgraph Host["局域网服务端 (Debian 13 Host)"]
        MQTT["Mosquitto Broker<br/>TCP :1883"]
        OTA_WEB["OTA Web 控制台 (ota_server.py)<br/>HTTP :8080 · ELF校验 · 熔断 · 回滚"]
    end

    subgraph Edge["边缘网关 (NanoPi R76S · ARM64)"]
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
        MCU["STM32F103C8T6<br/>+ JDY-31 (蓝牙 SPP) / JDY-24M"]
    end

    MQTT <== "MQTT JSON" ==> MC
    OTA_WEB <== "HTTP GET / Range" ==> OTA
    BLE <== "/dev/rfcomm0 (无线蓝牙) 或 /dev/ttyUSB0" ==> MCU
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
│   ├── config.h                   # 全局配置中心（版本号、服务端 IP、设备路径、特性开关）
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
└── Makefile                       # 原生编译 / ARM64 交叉编译 / 一键部署脚本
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

---

## 运行模式与硬件适配

通过修改 `src/config.h` 中的设备路径与初始化开关，支持从纯软件验证平滑过渡到无线蓝牙真机部署：

| 模式 | 所需环境 | `src/config.h` 配置 | 适用场景 |
| :--- | :--- | :--- | :--- |
| **无硬件模拟** | 仅一台 Debian 开发机 | `GW_DEVICE_FILE "/tmp/gateway_serial"`<br>`GW_ENABLE_BLE_AT_INIT 0` | 离线验证收发管道、粘包重组、MQTT 与 OTA 闭环 |
| **蓝牙 SPP 无线（推荐）** | R76S 内置蓝牙 + JDY-31 + STM32 | `GW_DEVICE_FILE "/dev/rfcomm0"`<br>`GW_ENABLE_BLE_AT_INIT 0` | 利用 R76S 蓝牙映射虚拟串口，无线连接离线单片机 |
| **串口有线直连** | R76S + CH340C USB-TTL + STM32 | `GW_DEVICE_FILE "/dev/ttyUSB0"`<br>`GW_ENABLE_BLE_AT_INIT 0` | 跳过无线链路，直接有线联调真实 UART 与单片机 |
| **BLE Mesh 组网** | R76S + USB-TTL + 2×JDY-24M + STM32 | `GW_DEVICE_FILE "/dev/ttyUSB0"`<br>`GW_ENABLE_BLE_AT_INIT 1` | 多节点无线 Mesh 组网（默认 `NETID=1234`，网关 `0102`） |

### 蓝牙 SPP 无线模式配置（JDY-31 + R76S）

1. **初次配置 JDY-31 参数（使用 CH340C USB 转 TTL）**：
   * **跳线帽与供电**：CH340C 跳线帽短接 **`S1-3V3`**（匹配 JDY-31 的 3.3V 串口电平），`5V -> VCC`（JDY-31 要求 3.6V~6V 供电）、`GND -> GND`、`TXD ↔ RXD` 交叉连接。
   * **AT 指令**：串口助手选 `9600` 波特率并勾选发送新行（`\r\n`），依次发送：
     ```text
     AT+BAUD8      # 升速至 115200 对齐网关串口配置
     AT+ENLOG0     # 关闭蓝牙连接/断开状态日志，防止污染二进制帧
     AT+RESET      # 复位生效
     ```
2. **连接 STM32F103C8T6**：拔掉 CH340C，将 JDY-31 接至 STM32（`5V -> VCC`、`GND -> GND`、`PA9(TX) -> RXD`、`PA10(RX) -> TXD`，串口配为 `115200 8N1`）。
3. **R76S 映射无线串口 `/dev/rfcomm0`**：
   ```bash
   # 配对 JDY-31-SPP（默认配对码 1234）
   bluetoothctl
   > scan on
   > pair <JDY-31_MAC>
   > trust <JDY-31_MAC>
   > quit

   # 绑定为标准 Linux 串口设备文件
   sudo rfcomm bind 0 <JDY-31_MAC> 1
   ```

---

## 快速上手

### 1. 安装依赖

```bash
# 编译与运行核心依赖（Debian 13 主机或 NanoPi R76S 均适用）
sudo apt update
sudo apt install -y build-essential git libpaho-mqtt-dev libcurl4-openssl-dev libssl-dev

# 局域网服务端额外安装 Mosquitto Broker
sudo apt install -y mosquitto mosquitto-clients

# 可选：在 Debian x86_64 开发机开启 ARM64 交叉编译（直接为 R76S 出包）
sudo dpkg --add-architecture arm64 && sudo apt update
sudo apt install -y gcc-aarch64-linux-gnu \
  libpaho-mqtt-dev:arm64 libcurl4-openssl-dev:arm64 libssl-dev:arm64
```

### 2. 编译构建

```bash
git clone https://github.com/libra085406/smart_gateway.git
cd smart_gateway

# 本机原生编译（自动输出至 build/x86_64/gateway 或 build/arm64/gateway）
make
./build/x86_64/gateway version

# 在 x86_64 开发机一键交叉编译 R76S ARM64 固件
make arm64 && file build/arm64/gateway
```

### 3. 本机无硬件模拟闭环验证

将 `src/config.h` 中的地址指向 `127.0.0.1`、设备路径设为 `"/tmp/gateway_serial"` 后重新 `make`，依次在终端运行：

```bash
# 终端 1：启动本地 MQTT Broker
mosquitto -p 1883 -v

# 终端 2：订阅网关上行主题
mosquitto_sub -h 127.0.0.1 -p 1883 -t "gateway_to_remote" -v

# 终端 3：前台运行网关业务进程
./build/x86_64/gateway app

# 终端 4：测试上行上报（终端 2 立即收到 JSON）与下行控制（文件末尾写入 AT+MESH 帧）
printf '\xf1\xdd\x07\x00\x88\xff\xff\x41\x42\x43' >> /tmp/gateway_serial
mosquitto_pub -h 127.0.0.1 -p 1883 -t "remote_to_gateway" -m '{"conn_type":1,"id":"0088","msg":"414243"}'
xxd /tmp/gateway_serial
```

---

## 配套 OTA 发布控制台

项目内置零依赖 Python Web 发布中心，用于管理固件版本与演练异常恢复场景：

```bash
./ota_server/start.sh          # 默认监听 0.0.0.0:8080，支持传参指定端口如 ./ota_server/start.sh 8090
```

浏览器访问 `http://127.0.0.1:8080` 即可使用以下能力：

* **ARM64 ELF 架构强校验**：自动解析上传文件的 ELF Header，严格拦截误传的 `x86_64` / `ARM32` 或脚本文件。
* **发布与一键回滚**：自动计算 SHA1 / SHA256、归档历史版本，回滚采用临时文件原子替换防止设备读到半截包。
* **安全与韧性演练**：内置 **紧急熔断开关（返回 HTTP 503）**、**SHA1 篡改故障注入**、**HTTP Range 206 断点续传** 及设备接入状态看板。

**R76S 端一键验收流程**：

```bash
# 1. 开发机将旧版 (3.0.0) 推送至 R76S
make deploy-arm64 PEER=root@<R76S_IP>

# 2. 修改 GW_VERSION_PATCH 为 1，执行 make arm64 并将 build/arm64/gateway 拖入控制台发布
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
| `make` | 自动识别宿主架构编译（输出至 `build/<arch>/gateway`） |
| `make arm64` | 在 x86_64 开发机交叉编译 R76S ARM64 固件（`build/arm64/gateway`） |
| `make deploy-arm64 PEER=root@<IP>` | 交叉编译并一键推送 ARM64 固件至 R76S `/usr/local/bin/gateway` |
| `./ota_server/start.sh [port]` | 启动局域网 OTA Web 发布控制台（默认 8080） |
| `/usr/local/bin/gateway daemon` | 启动后台守护模式（同时保活 `app` 与 `ota` 子进程） |
| `/usr/local/bin/gateway ota-once` | 立即触发一次远程版本检查、下载与 SHA1 校验 |
| `make clean` | 彻底清理所有架构的编译产物 |