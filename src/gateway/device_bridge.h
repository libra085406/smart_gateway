#ifndef __DEVICE_BRIDGE_H
#define __DEVICE_BRIDGE_H

#include "../base/double_buf.h"
#include <pthread.h>

/**
 * @brief 设备桥接核心结构体
 *        负责串联南向硬件（串口/蓝牙）与北向云端（MQTT），
 *        通过上下行双缓冲 + 线程池实现读写解耦
 */
typedef struct
{
    const char *filename;                  // 设备路径（如 /dev/rfcomm0、/dev/ttyUSB0 或 ./gateway_serial）
    int fd;                                // 设备文件描述符
    DoubleBuf_t *up_buffer;                // 上行双缓冲（串口 -> MQTT）
    DoubleBuf_t *down_buffer;              // 下行双缓冲（MQTT -> 串口）
    pthread_t read_thread;                 // 串口阻塞读线程
    pthread_mutex_t write_lock;            // 串行化串口写入与 200ms 限速的互斥锁
    volatile int is_running;               // 读线程运行标志（volatile 防止循环优化缓存）
    int (*post_read)(char *data, int len); // 读后拆包回调（硬件帧 -> 内部二进制消息）
    int (*pre_write)(char *data, int len); // 写前封包回调（内部二进制消息 -> 硬件帧）
    long last_write_time;                  // 上次写入设备的时间戳（ms）
} Device_t;

/**
 * @brief 初始化网关桥接服务（打开设备、创建双缓冲、初始化线程池与 MQTT 客户端）
 * @param filename 设备文件路径（/dev/ 开头按真实硬件打开，其余路径不存在时自动创建）
 * @return 成功返回全局 Device_t 句柄，失败返回 NULL
 */
Device_t *device_bridge_init(const char *filename);

/**
 * @brief 启动桥接服务（注册 MQTT 下行回调并拉起串口读线程）
 * @return 成功返回 0，失败返回 -1
 */
int device_bridge_start(void);

/**
 * @brief 按“先断输入 -> 停读线程 -> 排空线程池 -> 释放底层资源”的顺序安全关闭服务
 */
void device_bridge_close(void);

#endif