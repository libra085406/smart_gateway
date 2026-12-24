#ifndef __CONFIG_H
#define __CONFIG_H

/* 固件版本号 */
#define GW_VERSION_MAJOR        3
#define GW_VERSION_MINOR        0
#define GW_VERSION_PATCH        0

/* ============================================================================
 * 按目标架构自动区分默认环境（SERVER_IP / DEV 可通过 Makefile 命令行覆盖）
 *   - R76S (ARM64)        : 默认指向服务端 IP (192.168.10.100) + 无线蓝牙 /dev/rfcomm0
 *                           升级包路径：/var/lib/smart_gateway/gateway.update（持久化目录）
 *                           (若服务端 IP 变动，或改为 R76S 本机部署服务端，编译时传 SERVER_IP=<IP>)
 *   - 本机 Debian (x86_64): 默认指向本机 127.0.0.1 + 无线蓝牙 /dev/rfcomm0
 *                           升级包路径：/tmp/gateway.update（免 sudo 调试）
 *                           (若改用 USB-TTL 或模拟文件，编译时传 DEV=/dev/ttyUSB0 等覆盖)
 * ============================================================================ */
#define GW_LOG_FILE             "/tmp/gateway.log"

#ifdef __aarch64__
    /* R76S 生产/边缘环境：放到持久化目录，避免 /tmp 为 tmpfs 时重启丢失升级包 */
    #define GW_OTA_LOCAL_PATH   "/var/lib/smart_gateway/gateway.update"
    #ifndef GW_SERVER_HOST
        #define GW_SERVER_HOST  "192.168.10.100"
    #endif
    #ifndef GW_DEVICE_FILE
        #define GW_DEVICE_FILE  "/dev/rfcomm0"
    #endif
    #define GW_MQTT_CLIENT_ID   "smart_gateway_r76s"
#else
    /* 本机 x86_64 调试环境：放 /tmp 免 sudo 权限即可验证下载与 SHA1 校验 */
    #define GW_OTA_LOCAL_PATH   "/tmp/gateway.update"
    #ifndef GW_SERVER_HOST
        #define GW_SERVER_HOST  "127.0.0.1"
    #endif
    #ifndef GW_DEVICE_FILE
        #define GW_DEVICE_FILE  "/dev/rfcomm0"
    #endif
    #define GW_MQTT_CLIENT_ID   "smart_gateway_x86"
#endif

/* MQTT 服务端（自动拼接 GW_SERVER_HOST） */
#define GW_MQTT_ADDRESS         "tcp://" GW_SERVER_HOST ":1883"
#define GW_MQTT_TOPIC_R2G       "remote_to_gateway"
#define GW_MQTT_TOPIC_G2R       "gateway_to_remote"
#define GW_MQTT_QOS             1
#define GW_MQTT_TIMEOUT_MS      10000L

/* 0=跳过 JDY-24M 的 AT 握手（用于 JDY-31 / 直连 STM32 / 普通文件模拟）；1=真实 JDY-24M */
#ifndef GW_ENABLE_BLE_AT_INIT
    #define GW_ENABLE_BLE_AT_INIT   0
#endif
#define GW_BLE_NETID            "1234"
#define GW_BLE_MADDR            "0102"

/* OTA 服务端（自动拼接 GW_SERVER_HOST） */
#define GW_OTA_URL_FILEINFO     "http://" GW_SERVER_HOST ":8080/fileinfo.json"
#define GW_OTA_URL_DOWNLOAD     "http://" GW_SERVER_HOST ":8080/download/gateway"

/* 0=调试模式（OTA 校验通过或守护重启超限时不重启整机）；1=生产模式自动重启 */
#ifndef GW_ENABLE_REBOOT
    #define GW_ENABLE_REBOOT        0
#endif

#endif