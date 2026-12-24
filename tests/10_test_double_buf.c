#define _GNU_SOURCE
#include "../src/base/double_buf.h"
#include "../thirdparty/log/log.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define BUF_CAPACITY 1000
#define WRITE_LEN    255
#define READ_LEN     300
#define MSG_COUNT    10

// 写线程：每隔 30ms 写入一帧数据
static void *writer_thread(void *arg)
{
    DoubleBuf_t *buf = (DoubleBuf_t *)arg;
    char msg[64];

    for (int i = 0; i < MSG_COUNT; i++)
    {
        sprintf(msg, "frame-%02d", i);
        int len = (int)strlen(msg);

        // 写满时短暂等待读线程消费交换
        while (double_buf_write(buf, msg, len) != 0)
        {
            usleep(10 * 1000);
        }
        log_debug("[写线程] 写入: %s, len: %d", msg, len);
        usleep(30 * 1000);
    }
    return NULL;
}

// 读线程：持续读取数据，读空时稍作休眠后重试
static void *reader_thread(void *arg)
{
    DoubleBuf_t *buf = (DoubleBuf_t *)arg;
    char read_buf[READ_LEN];
    int read_cnt = 0;

    while (read_cnt < MSG_COUNT)
    {
        int data_len = double_buf_read(buf, read_buf, sizeof(read_buf));
        if (data_len > 0)
        {
            read_cnt++;
            log_debug("[读线程] 读出: %.*s, len: %d", data_len, read_buf, data_len);
        }
        else
        {
            usleep(15 * 1000);
        }
    }
    return NULL;
}

int main(void)
{
    // 1. 初始化双缓冲区
    DoubleBuf_t *buf = double_buf_init(BUF_CAPACITY);
    if (buf == NULL)
    {
        log_error("double_buf_init failed");
        return -1;
    }

    // 2. 满帧测试（沿用旧用例：写入并读取 255 字节最大值）
    char data_buf[WRITE_LEN];
    char read_buf[READ_LEN];
    memset(data_buf, 'a', sizeof(data_buf));

    if (double_buf_write(buf, data_buf, sizeof(data_buf)) == 0)
    {
        int data_len = double_buf_read(buf, read_buf, sizeof(read_buf));
        if (data_len > 0)
        {
            log_debug("满帧读取: %.*s, len: %d", data_len, read_buf, data_len);
        }
        else
        {
            log_error("double_buf_read failed, ret: %d", data_len);
        }
    }

    // 3. 边界测试：空缓冲读取 & 超长帧(256字节)写入
    int ret = double_buf_read(buf, read_buf, sizeof(read_buf));
    log_debug("空缓冲读取返回值(预期 -1): %d", ret);

    char over_buf[WRITE_LEN + 1];
    memset(over_buf, 'b', sizeof(over_buf));
    ret = double_buf_write(buf, over_buf, sizeof(over_buf));
    log_debug("超长帧写入返回值(预期 -1): %d", ret);

    // 4. 多线程并发读写测试（验证读写分离与自动交换）
    log_debug("开始多线程并发读写测试...");
    pthread_t w_tid, r_tid;
    pthread_create(&w_tid, NULL, writer_thread, buf);
    pthread_create(&r_tid, NULL, reader_thread, buf);

    pthread_join(w_tid, NULL);
    pthread_join(r_tid, NULL);

    // 5. 释放资源
    double_buf_free(buf);
    log_debug("double_buf_free 完成，测试结束");
    return 0;
}