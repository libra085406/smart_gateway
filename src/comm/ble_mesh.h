#ifndef __BLE_MESH_H
#define __BLE_MESH_H

#include "../gateway/device_bridge.h"

/**
 * @brief JDY-24M 蓝牙模块 AT+BAUD 指令对应的波特率编码字符
 */
typedef enum
{
    BLE_BAUD_9600 = '4',   // AT+BAUD4 -> 9600
    BLE_BAUD_115200 = '8', // AT+BAUD8 -> 115200
} BleBaud_t;

/** @brief 发送 AT 测试指令探测蓝牙模块是否在线（0: 成功, -1: 失败） */
int ble_mesh_status(int fd);

/** @brief 修改蓝牙广播名称（AT+NAME） */
int ble_mesh_rename(int fd, const char *name);

/** @brief 修改蓝牙串口波特率（AT+BAUD，需复位生效） */
int ble_mesh_set_baudrate(int fd, BleBaud_t baud);

/** @brief 复位蓝牙模块（AT+RESET） */
int ble_mesh_reset(int fd);

/** @brief 设置 Mesh 组网 ID（AT+NETID，4 位十六进制字符串） */
int ble_mesh_set_netid(int fd, const char *net_id);

/** @brief 设置本机 Mesh 短地址（AT+MADDR，4 位十六进制字符串） */
int ble_mesh_set_mac(int fd, const char *mac);

/**
 * @brief 初始化 BLE Mesh 驱动并向 Device_t 注册收发钩子
 * @param device 设备桥接对象指针
 * @return 成功返回 0，失败返回 -1
 */
int ble_mesh_init(Device_t *device);

/**
 * @brief 写前封包：内部二进制帧 -> 兼容 JDY-24M 协议的 AT+MESH 串口帧
 * @param data     原地转换缓冲区（调用方需保证容量 >= 32 字节）
 * @param data_len 输入内部二进制帧长度
 * @return 成功返回封包后的串口帧长度，失败返回 -1
 */
int ble_mesh_pre_write(char *data, int data_len);

/**
 * @brief 读后拆包：兼容 JDY-24M 协议的串口字节流 -> 内部二进制帧（带滑窗粘包/半包重组）
 * @param data     输入为本次 read 读到的原始串口数据；若拼出完整帧，原地覆写为内部二进制帧（调用方需保证容量 >= 17 字节）
 * @param data_len 本次读到的字节数
 * @return 拼出完整帧时返回内部二进制帧长度（粘包时一次仅返回一帧，剩余字节待下次有新数据调用时提取）；数据不足（半包）或无效时返回 0
 */
int ble_mesh_post_read(char *data, int data_len);

#endif