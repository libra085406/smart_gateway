#ifndef __DOUBLE_BUF_H
#define __DOUBLE_BUF_H

#include <pthread.h>

typedef struct
{
    unsigned char *ptr; // 缓冲区指针
    int total_size;     // 缓冲区总大小
    int current_len;    // 当前有效数据长度
} SubBuf_t;

typedef struct
{
    SubBuf_t *sub_bufs[2];     // 双子缓冲区
    int read_index;            // 读索引
    int write_index;           // 写索引
    pthread_mutex_t read_lock; // 读锁
    pthread_mutex_t write_lock;// 写锁
} DoubleBuf_t;

DoubleBuf_t *double_buf_init(int sub_buf_size);
void double_buf_free(DoubleBuf_t *buf);
int double_buf_write(DoubleBuf_t *buf, const char *data, int data_len);
int double_buf_read(DoubleBuf_t *buf, char *out_buf, int buf_size);

#endif