#ifndef __DOUBLE_BUF_H
#define __DOUBLE_BUF_H

#include <pthread.h>

/**
 * @brief 单个子缓冲区结构
 *        内部以“[1字节长度][帧数据]”的格式紧凑存储多帧二进制数据
 */
typedef struct
{
    unsigned char *ptr; // 堆上分配的缓冲区首地址
    int total_size;     // 缓冲区总容量（字节）
    int current_len;    // 当前已写入的总字节数（含每帧 1 字节长度头）
} SubBuf_t;

/**
 * @brief 双缓冲区结构（读写分离，减少读写线程间的锁竞争）
 *        - 读线程只操作 sub_bufs[read_index]（受 read_lock 保护）
 *        - 写线程只操作 sub_bufs[write_index]（受 write_lock 保护）
 *        - 仅在读缓冲区为空时交换读写索引（需按 read_lock -> write_lock 顺序加锁防死锁）
 */
typedef struct
{
    SubBuf_t *sub_bufs[2];      // 两个子缓冲区指针（一个用于读，一个用于写）
    int read_index;             // 当前读缓冲区下标（0 或 1）
    int write_index;            // 当前写缓冲区下标（1 或 0）
    pthread_mutex_t read_lock;  // 读操作互斥锁
    pthread_mutex_t write_lock; // 写操作互斥锁
} DoubleBuf_t;

/**
 * @brief 初始化双缓冲区
 * @param sub_buf_size 单个子缓冲区的字节容量（总内存约为 2 * sub_buf_size）
 * @return 成功返回双缓冲区句柄，失败返回 NULL
 */
DoubleBuf_t *double_buf_init(int sub_buf_size);

/**
 * @brief 销毁双缓冲区，释放互斥锁及所有堆内存
 * @param buf 双缓冲区句柄（允许为 NULL）
 */
void double_buf_free(DoubleBuf_t *buf);

/**
 * @brief 向写缓冲区写入一帧数据（自动在头部添加 1 字节长度前缀）
 * @param buf      双缓冲区句柄
 * @param data     待写入的二进制数据
 * @param data_len 数据长度，范围 1~255 字节
 * @return 成功返回 0，参数非法或空间不足返回 -1
 */
int double_buf_write(DoubleBuf_t *buf, const char *data, int data_len);

/**
 * @brief 从读缓冲区取出一帧数据（FIFO 顺序，读空时自动与写缓冲区交换）
 * @param buf      双缓冲区句柄
 * @param out_buf  调用方提供的接收缓冲区
 * @param buf_size 接收缓冲区容量（字节）
 * @return 成功返回实际读取的帧字节数，缓冲区为空或异常返回 -1
 */
int double_buf_read(DoubleBuf_t *buf, char *out_buf, int buf_size);

#endif