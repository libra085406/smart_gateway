#ifndef __DEVICE_BRIDGE_H
#define __DEVICE_BRIDGE_H

#include "double_buf.h"
#include <pthread.h>

typedef struct
{
    const char *filename;                  // 设备路径（如 /dev/ttyUSB0 或 /tmp/gateway_serial）
    int fd;                                // 设备文件描述符
    DoubleBuf_t *up_buffer;                // 上行双缓冲（串口 -> MQTT）
    DoubleBuf_t *down_buffer;              // 下行双缓冲（MQTT -> 串口）
    pthread_t read_thread;                 // 串口读线程
    pthread_mutex_t write_lock;            // 串行化串口写入与 200ms 限速锁
    volatile int is_running;               // 读线程运行标志
    int (*post_read)(char *data, int len); // 读后拆包回调（硬件帧 -> 内部消息）
    int (*pre_write)(char *data, int len); // 写前封包回调（内部消息 -> 硬件帧）
    long last_write_time;                  // 上次写入时间戳（ms）
} Device_t;

Device_t *device_bridge_init(const char *filename);
int device_bridge_start(void);
void device_bridge_close(void);

#endif