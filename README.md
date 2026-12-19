# SmartGateway —— 嵌入式 Linux 智能物联网网关

![Language](https://img.shields.io/badge/Language-C11%20%2F%20POSIX-blue)
![Platform](https://img.shields.io/badge/Target-NanoPi%20R76S%20(RK3576%20ARM64)-green)
![OS](https://img.shields.io/badge/OS-Debian%2013%20Trixie%20Core-orange)
![Protocol](https://img.shields.io/badge/Protocol-MQTT%20%7C%20BLE%20Mesh%20%7C%20HTTP%20OTA-purple)

一个用纯 C 语言和 Linux POSIX 标准编写的嵌入式物联网网关。你可以把它理解成家里常见的**“小米多模网关 / 涂鸦网关”的开源硬核版**：运行在 NanoPi R76S（嵌入式 Linux）上，一边连着局域网/云端服务器，一边通过串口连着底层单片机设备，负责把两边的消息互相翻译、安全转发，并支持远程一键在线升级（OTA）。

---

## 1. 设计初衷：为什么要做这个网关？

现实中的智能家居（比如纽扣电池供电的温湿度计、无线开关、STM32 控制的继电器）通常**不能直接连 Wi-Fi**：

1. **省电与省钱**：Wi-Fi 功耗太高，电池撑不过几天；而蓝牙 Mesh / 串口这类短距通信芯片便宜又省电。
2. **不拖垮路由器**：家里几十个底层设备如果全连路由器会卡顿掉线；把它们全部汇总到**一台插电的 Linux 网关**上，路由器眼里只多了 1 个设备。
3. **为什么要跑在嵌入式 Linux 上（而不是单片机裸机/RTOS）？**
   * **进程隔离更稳**：把“业务收发”和“在线升级”拆成独立进程，哪怕业务代码收到乱码崩了，守护进程 3 秒内自动把它拉活，不影响 SSH 运维和远程升级。
   * **“一切皆文件”好调试**：在 Linux 里，插上 USB 转 TTL 串口是文件（`/dev/ttyUSB0`），电脑上的普通测试文件也是文件（`/tmp/gateway_serial`）。同一套代码用 `open / read / write` 读写，**手头没硬件也能在电脑上跑通全流程**。
   * **轻量级应用 OTA**：不用重刷几个 G 的系统镜像，只通过 HTTP 下载几十 KB 的新 `gateway` 程序，核对 SHA1 指纹无误后自动替换重启。

---

## 2. 它是怎么工作的？（30 秒看懂）

整个程序编译出来只有一个可执行文件 `gateway`，但跑起来之后，它会根据不同参数化身成**三个配合干活的角色**，就像一家快递中转站：

| 角色 | 启动命令（以 R76S 为例） | 大白话职责 |
| :--- | :--- | :--- |
| **保姆（守护进程）** | `./build/arm64/gateway daemon` | 躲在后台不干具体业务，每 3 秒查一次岗，发现“翻译官”或“升级员”挂了就立刻拉起来 |
| **翻译官（业务进程）** | `./build/arm64/gateway app` | 核心主力：一头连着 MQTT 服务器收发 JSON，另一头盯着串口读写二进制数据，负责双向翻译 |
| **升级员（OTA 进程）** | `./build/arm64/gateway ota` | 定期去 HTTP 升级服务器查有没有新版本；发现新版就下载并校验 SHA1，坏包直接删掉 |

### 一条数据是怎么流转的？

假设你在电脑上发一条 MQTT 指令，想给编号为 `0088` 的 STM32 发送字符 `"ABC"`（十六进制 `41 42 43`）：

* **下行（电脑控制设备）**：
  1. 电脑通过 MQTT 发送人类可读的 JSON：`{"conn_type":1,"id":"0088","msg":"414243"}`
  2. **`mqtt_client`** 收到消息后，交给 **`msg_codec`** 压缩成 8 字节内部格式：`01 02 03 00 88 41 42 43`
  3. 数据先丢进 **下行双缓冲（`double_buf`）** 排队，防止网速太快把慢速串口冲垮
  4. **线程池（`thread_pool`）** 里的工人取出数据，严格限速（两次发送间隔 ≥ 200 ms），调用 **`ble_mesh`** 套上蓝牙模块认的帧头帧尾：`AT+MESH\0` + `00 88` + `41 42 43` + `\r\n`
  5. 最后通过 **`serial_port`** 写进 `/dev/ttyUSB0`，发给蓝牙模块或直连的 STM32。

* **上行（设备上报电脑）**：
  把上面 5 步完全倒过来——串口读线程收到 `F1 DD ...` 原始字节流 → `ble_mesh` 处理粘包/半包拆出有效数据 → 进上行双缓冲 → 线程池工人调用 `msg_codec` 转回 JSON → `mqtt_client` 推送到 `gateway_to_remote` 主题。

---

## 3. 逻辑架构与代码分层

### 3.1 系统整体拓扑

```text
+-----------------------------------------------------------------------+
|                       Debian 13 主机 (局域网服务端)                      |
|  +-----------------------+          +------------------------------+  |
|  |  Mosquitto Broker     |          |  OTA 控制台 (ota_server.py)   |  |
|  |  TCP :1883            |          |  HTTP :8080                  |  |
|  |  - gateway_to_remote  |          |  - /fileinfo.json            |  |
|  |  - remote_to_gateway  |          |  - /download/gateway         |  |
|  +-----------+-----------+          +--------------+---------------+  |
+--------------|-------------------------------------|------------------+
               | TCP / MQTT                          | HTTP / GET
===============|============= 局域网 (LAN) ===========|==================
               |                                     |
+--------------|-------------------------------------|------------------+
|  NanoPi R76S (RK3576, Debian 13 Trixie Core ARM64) |                  |
|                                                    |                  |
|  [gateway daemon] (后台守护进程: fork/execv/waitpid 3s 巡检保活)         |
|       |                                            |                  |
|       +---> [gateway app]                          +---> [gateway ota]|
|       |      ├─ 串口读线程 (read -> ble_mesh 拆包)         ├─ HTTP 查版本|
|       |      ├─ 上行双缓冲 (double_buf + mutex)           ├─ 下载固件包  |
|       |      ├─ 下行双缓冲 (double_buf + mutex)           └─ SHA1 校验  |
|       |      ├─ 线程池 (pthread x5 + POSIX mqueue)                    |
|       |      └─ MQTT 客户端 (Paho 异步回调)                            |
|       |                                                               |
|       +====== /dev/ttyUSB0 (USB-TTL, 115200 8N1 Raw) =================+
+------------------------------------|----------------------------------+
                                     | UART (或经 JDY-24M 无线透传)
                       +-------------+-------------+
                       | STM32F103C8T6 节点 (0088) |
                       +---------------------------+
```

### 3.2 为什么拆成 5 层目录？（谁调谁一目了然）

所有代码从底层工具到顶层入口自底向上分层，**上层调下层，下层不依赖上层**，函数前缀与文件名严格一致：

```text
smart_gateway/
├── src/
│   ├── main.c                  # [总入口] 解析命令参数 (app / daemon / ota / ota-once / version)
│   ├── config.h                # [配置中心] 集中管理版本号、IP、串口路径、模拟/真机开关
│   ├── base/                   # [L1 基础零件层] 纯通用并发工具，换任何项目都能直接复用
│   │   ├── utils.c / .h        #   单调毫秒时钟、字节数组 ↔ 十六进制字符串互转
│   │   ├── double_buf.c / .h   #   双缓冲队列（读写双锁隔离，空时切索引）
│   │   └── thread_pool.c / .h  #   基于 POSIX 消息队列的线程池（支持毒丸任务安全退出）
│   ├── comm/                   # [L2 通信协议层] 只管“怎么翻译”和“怎么收发”，不管业务调度
│   │   ├── msg_codec.c / .h    #   内部二进制帧 ↔ JSON 双向编解码
│   │   ├── serial_port.c / .h  #   Linux termios 串口参数配置（仅依赖文件描述符 fd）
│   │   ├── ble_mesh.c / .h     #   JDY-24M AT 握手、帧封包、滑窗粘包/半包重组（兼容无硬件模拟）
│   │   └── mqtt_client.c / .h  #   Paho MQTT 连接、订阅、发布与异步收包回调
│   ├── gateway/                # [L3 核心业务层] 把 L1 和 L2 组装成完整数据管道
│   │   ├── device_bridge.c / .h#   串接串口读线程、双缓冲、线程池限速下发与 MQTT 回调
│   │   └── gateway_app.c / .h  #   app 子进程外壳：注册退出信号、启停桥接器
│   ├── ota/                    # [L4 在线升级层] 独立升级引擎
│   │   ├── http_client.c / .h  #   libcurl HTTP GET 与流式下载（自动拦截 4xx/5xx 异常）
│   │   └── ota_manager.c / .h  #   三段版本比对、OpenSSL EVP SHA1 校验与每日巡检循环
│   └── daemon/                 # [L5 进程守护层] 后台高可用保姆
│       ├── subproc.c / .h      #   通过 /proc/self/exe 拉起子进程、waitpid 回收与异常计数
│       └── daemon_main.c / .h  #   daemon() 后台化、日志重定向到文件、3 秒定时巡检
├── thirdparty/                 # 第三方源码（cJSON、rxi/log.c）
├── tests/                      # 各底层模块的独立单元测试
├── deploy/
│   └── smart-gateway.service   # Debian 13 systemd 开机自启与 OTA 原子替换配置
├── build/                      # 自动生成的编译产物（按架构隔离，不入 Git 库）
│   ├── x86_64/                 #   Debian 本机模拟产物 (gateway)
│   └── arm64/                  #   NanoPi R76S 真机产物 (gateway)
├── Makefile                    # 一键原生编译 / ARM64 交叉编译 / 部署脚本
└── README.md
```

---

## 4. 硬件环境与三种玩法

本项目不需要一开始就买齐全部硬件，支持从“纯软件模拟”平滑过渡到“真机无线”：

| 运行模式 | 需要准备什么 | `src/config.h` 关键配置 | 适用阶段 |
| :--- | :--- | :--- | :--- |
| **模式 1：纯软件无硬件模拟** | 仅一台 Debian 电脑 | `GW_DEVICE_FILE "/tmp/gateway_serial"`<br>`GW_ENABLE_BLE_AT_INIT 0` | 刚拉下代码，验证收发、拆包、MQTT 与 OTA 逻辑 |
| **模式 2：USB-TTL 直连 STM32** | R76S + USB 转 TTL + STM32 核心板 | `GW_DEVICE_FILE "/dev/ttyUSB0"`<br>`GW_ENABLE_BLE_AT_INIT 0` | 跳过蓝牙，验证真实 Linux 串口硬件与单片机双向通信 |
| **模式 3：双 JDY-24M 蓝牙 Mesh** | R76S + USB 转 TTL + 2 块 JDY-24M + STM32 | `GW_DEVICE_FILE "/dev/ttyUSB0"`<br>`GW_ENABLE_BLE_AT_INIT 1` | 完整无线 Mesh 组网部署（`NETID=1234`，网关 `0102`，节点 `0088`） |

> **硬件接线提醒**：USB 转 TTL 与 JDY-24M / STM32 连接时务必使用 **3.3V** 电平，串口信号交叉连接（`TXD ↔ RXD`、`RXD ↔ TXD`）并确保两板共地（`GND ↔ GND`）。

---

## 5. 通信协议速查表

| 协议层级 | 字节 / 字段结构 | 示例 |
| :--- | :--- | :--- |
| **MQTT JSON（外部可读）** | `conn_type`(1=蓝牙) + Hex 格式的 `id` 与 `msg` | `{"conn_type":1,"id":"0088","msg":"414243"}` |
| **网关内部二进制（中转）** | `[类型 1B][ID长 1B][消息长 1B][ID][消息]` | `01 02 03 00 88 41 42 43` |
| **JDY-24M 下行串口帧** | `"AT+MESH\0"(8B)` + `目标地址(2B)` + `消息(≤12B)` + `"\r\n"` | `41 54 2B 4D 45 53 48 00 00 88 41 42 43 0D 0A` |
| **JDY-24M 上行串口帧** | `F1 DD` + `后续长度(1B)` + `源地址(2B)` + `目标地址(2B)` + `消息` | `F1 DD 07 00 88 FF FF 41 42 43` |
| **OTA 版本描述 JSON** | `major` / `minor` / `patch` 整数 + 40 位小写 `sha1` | `{"major":3,"minor":0,"patch":1,"sha1":"a1b2..."}` |

---

## 6. 手把手快速开始

### 6.1 安装依赖

**1. 原生编译依赖（Debian 13 电脑或 NanoPi R76S 均适用）：**

```bash
sudo apt update
sudo apt install -y build-essential git libpaho-mqtt-dev libcurl4-openssl-dev libssl-dev
```

**2. 局域网服务端依赖（仅需在跑 MQTT Broker 的 Debian 电脑安装）：**

```bash
sudo apt install -y mosquitto mosquitto-clients
```

**3. 可选：在 Debian x86_64 电脑开启 ARM64 交叉编译（直接为 R76S 出包）：**

```bash
sudo dpkg --add-architecture arm64
sudo apt update
sudo apt install -y gcc-aarch64-linux-gnu \
  libpaho-mqtt-dev:arm64 libcurl4-openssl-dev:arm64 libssl-dev:arm64
```

### 6.2 拉取代码与编译

```bash
git clone [https://github.com/libra085406/smart_gateway.git](https://github.com/libra085406/smart_gateway.git)
cd smart_gateway

# 本机原生编译（Debian 产出 build/x86_64/gateway；R76S 产出 build/arm64/gateway）
make
./build/x86_64/gateway version

# 在 Debian 笔记本上直接交叉编译 R76S 的 ARM64 固件
make arm64 && file build/arm64/gateway
```

### 6.3 本机无硬件模拟联调（推荐新手先跑一遍）

1. 修改 `src/config.h`，把地址与设备路径改为本机模拟值后重新 `make`：
   ```c
   #define GW_MQTT_ADDRESS         "tcp://127.0.0.1:1883"
   #define GW_DEVICE_FILE          "/tmp/gateway_serial"
   #define GW_ENABLE_BLE_AT_INIT   0
   #define GW_OTA_URL_FILEINFO     "[http://127.0.0.1:8080/fileinfo.json](http://127.0.0.1:8080/fileinfo.json)"
   #define GW_OTA_URL_DOWNLOAD     "[http://127.0.0.1:8080/download/gateway](http://127.0.0.1:8080/download/gateway)"
   ```
2. **终端 1**：启动本地 MQTT 服务器：
   ```bash
   mosquitto -p 1883 -v
   ```
3. **终端 2**：订阅上行主题，等待查看网关上报的数据：
   ```bash
   mosquitto_sub -h 127.0.0.1 -p 1883 -t "gateway_to_remote" -v
   ```
4. **终端 3**：前台运行网关业务进程（`ble_mesh` 会自动识别普通文件并跳过串口硬件握手）：
   ```bash
   ./build/x86_64/gateway app
   ```
5. **终端 4**：模拟上下行双向发包：
   ```bash
   # ① 模拟底层设备发数据给网关 -> 终端 2 应立刻打印出 JSON
   printf '\xf1\xdd\x07\x00\x88\xff\xff\x41\x42\x43' >> /tmp/gateway_serial

   # ② 模拟云端下发指令给网关 -> 用 xxd 可看到文件末尾写入了 AT+MESH 帧
   mosquitto_pub -h 127.0.0.1 -p 1883 -t "remote_to_gateway" \
     -m '{"conn_type":1,"id":"0088","msg":"414243"}'
   xxd /tmp/gateway_serial
   ```

### 6.4 R76S 真机运行与局域网 OTA 升级

1. **确认串口权限**：把 USB 转 TTL 插入 R76S，确认生成 `/dev/ttyUSB0` 并给当前用户串口权限：
   ```bash
   ls -l /dev/ttyUSB*
   sudo usermod -aG dialout $USER
   ```
2. **交叉编译并推送到 R76S**：在 Debian 上把 `src/config.h` 里的 MQTT 和 OTA 地址改为笔记本局域网 IP、设备路径改为 `"/dev/ttyUSB0"`，直接编译推送（或在 R76S 本机执行 `make`）：
   ```bash
   make deploy-arm64 PEER=root@<R76S_IP>
   ```
3. **在 R76S 上测试后台守护模式**：
   ```bash
   /usr/local/bin/gateway daemon
   ps -ef | grep gateway      # 可同时看到 daemon / app / ota 三个进程
   tail -f /tmp/gateway.log   # 实时查看守护与子进程日志
   ```
4. **触发 OTA 在线升级验收**：
   * 在 Debian 上将 `GW_VERSION_PATCH` 改为 `1`（`3.0.1`），执行 `make arm64` 编出新版 `build/arm64/gateway`，直接拖进 `ota_server.py` Web 控制台（端口 `8080`）发布；控制台会自动完成 ARM64 ELF 校验与 SHA1 计算。
   * 在运行 `3.0.0` 的 R76S 上执行单次升级检测并验收：
     ```bash
     /usr/local/bin/gateway ota-once
     sha1sum /tmp/gateway.update
     chmod +x /tmp/gateway.update && /tmp/gateway.update version
     ```
   * 验收通过后，可在 OTA 控制台打开 **“模拟 SHA1 篡改”** 和 **“紧急熔断（503）”** 开关，验证 R76S 端是否能准确拦截 503 并自动删除校验失败的损坏固件。

---

## 7. 生产部署：Debian 13 `systemd` 开机自启与原子换包

项目已在 `deploy/smart-gateway.service` 提供现成的 `systemd` 服务文件。它在每次启动服务前通过 `ExecStartPre` 自动检查 `/tmp/gateway.update`，先备份旧版为 `/usr/local/bin/gateway.old`，再原子替换新版并加执行权限。

在 NanoPi R76S 上启用服务：

```bash
sudo cp build/arm64/gateway /usr/local/bin/gateway
sudo cp deploy/smart-gateway.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now smart-gateway.service
sudo systemctl status smart-gateway.service
```

---

## 8. 常用命令速查

| 命令 | 说明 |
| :--- | :--- |
| `make` | 自动识别本机架构编译（Debian → `build/x86_64/gateway`，R76S → `build/arm64/gateway`） |
| `make arm64` | 在 Debian 笔记本上交叉编译 R76S 固件至 `build/arm64/gateway` |
| `make clean` | 彻底清理所有编译产物目录 |
| `./build/x86_64/gateway version` | 查看本机编译产物版本号 |
| `./build/x86_64/gateway app` | 前台启动核心路由进程（适合串口与 MQTT 联调） |
| `/usr/local/bin/gateway daemon` | 后台守护模式运行（自动拉起并保活 `app` 与 `ota`） |
| `/usr/local/bin/gateway ota-once` | 立即执行一次 OTA 检查、下载与 SHA1 校验 |
| `make deploy-arm64 PEER=root@<R76S_IP>` | 一键交叉编译并推送 ARM64 固件到 R76S `/usr/local/bin/gateway` |