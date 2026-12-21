#ifndef __CONFIG_H
#define __CONFIG_H

/* 固件版本号 */
#define GW_VERSION_MAJOR        3
#define GW_VERSION_MINOR        0
#define GW_VERSION_PATCH        0

/* 运行与升级文件路径（注意：/tmp 为内存盘，生产开启重启升级时需改到 /root 等持久化目录） */
#define GW_LOG_FILE             "/tmp/gateway.log"
#define GW_OTA_LOCAL_PATH       "/tmp/gateway.update"

/* MQTT 服务端（本机模拟用 127.0.0.1，R76S 真机填 Debian 局域网 IP） */
#define GW_MQTT_ADDRESS         "tcp://192.168.10.100:1883"
#define GW_MQTT_CLIENT_ID       "smart_gateway_r76s"
#define GW_MQTT_TOPIC_R2G       "remote_to_gateway"
#define GW_MQTT_TOPIC_G2R       "gateway_to_remote"
#define GW_MQTT_QOS             1
#define GW_MQTT_TIMEOUT_MS      10000L

/* 南向串口设备：R76S 真机用 "/dev/ttyUSB0"，本机无硬件模拟用 "/tmp/gateway_serial" */
#define GW_DEVICE_FILE          "/dev/ttyUSB0"

/* 0=跳过 JDY-24M 的 AT 握手（用于直连 STM32 或普通文件模拟）；1=启用真实 JDY-24M 初始化 */
#define GW_ENABLE_BLE_AT_INIT   0
#define GW_BLE_NETID            "1234"
#define GW_BLE_MADDR            "0102"

/* OTA 服务端（本机模拟用 127.0.0.1，R76S 真机填 Debian 局域网 IP） */
#define GW_OTA_URL_FILEINFO     "http://192.168.10.100:8080/fileinfo.json"
#define GW_OTA_URL_DOWNLOAD     "http://192.168.10.100:8080/download/gateway"

/* 0=调试模式（OTA 校验通过或守护重启超限时不重启整机）；1=生产模式自动重启 */
#define GW_ENABLE_REBOOT        0

#endif