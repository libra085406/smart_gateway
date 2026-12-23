#ifndef __CONFIG_H
#define __CONFIG_H

/* 固件版本号 */
#define GW_VERSION_MAJOR        3
#define GW_VERSION_MINOR        0
#define GW_VERSION_PATCH        0

/* 运行与升级文件路径（注意：/tmp 为内存盘，生产开启重启升级时需改到 /root 等持久化目录） */
#define GW_LOG_FILE             "/tmp/gateway.log"
#define GW_OTA_LOCAL_PATH       "/tmp/gateway.update"

/* ============================================================================
 * 按目标架构自动区分默认环境（均可通过 Makefile 命令行 SERVER_IP= / DEV= 覆盖）
 *   - R76S (ARM64)       : 默认指向 R76S 固定 IP (192.168.10.168) + 无线蓝牙 /dev/rfcomm0
 *                          (若回宿舍把 MQTT/OTA 跑在电脑上，编译时传 SERVER_IP=<电脑IP> 即可)
 *   - 本机 Debian (x86_64): 默认指向本机 127.0.0.1 + USB-TTL /dev/ttyUSB0
 * ============================================================================ */
#ifdef __aarch64__
    #ifndef GW_SERVER_HOST
        #define GW_SERVER_HOST      "192.168.10.168"
    #endif
    #ifndef GW_DEVICE_FILE
        #define GW_DEVICE_FILE      "/dev/rfcomm0"
    #endif
    #define GW_MQTT_CLIENT_ID       "smart_gateway_r76s"
#else
    #ifndef GW_SERVER_HOST
        #define GW_SERVER_HOST      "127.0.0.1"
    #endif
    #ifndef GW_DEVICE_FILE
        #define GW_DEVICE_FILE      "/dev/ttyUSB0"
    #endif
    #define GW_MQTT_CLIENT_ID       "smart_gateway_x86"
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