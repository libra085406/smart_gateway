#ifndef __BLE_MESH_H
#define __BLE_MESH_H

#include "device_bridge.h"

typedef enum
{
    BLE_BAUD_9600 = '4',
    BLE_BAUD_115200 = '8',
} BleBaud_t;

int ble_mesh_status(int fd);
int ble_mesh_rename(int fd, const char *name);
int ble_mesh_set_baudrate(int fd, BleBaud_t baud);
int ble_mesh_reset(int fd);
int ble_mesh_set_netid(int fd, const char *net_id);
int ble_mesh_set_mac(int fd, const char *mac);

/**
 * @brief 初始化 BLE Mesh 驱动并向 Device_t 注册收发钩子
 */
int ble_mesh_init(Device_t *device);

/**
 * @brief 写前封包：内部二进制帧 -> JDY-24M AT+MESH 串口帧
 */
int ble_mesh_pre_write(char *data, int data_len);

/**
 * @brief 读后拆包：JDY-24M 串口字节流 -> 内部二进制帧（带滑窗粘包/半包重组）
 */
int ble_mesh_post_read(char *data, int data_len);

#endif