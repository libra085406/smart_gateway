#include "double_buf.h"
#include "log/log.h"
#include <stdlib.h>
#include <string.h>

static SubBuf_t *sub_buf_create(int size)
{
    SubBuf_t *sub = (SubBuf_t *)malloc(sizeof(SubBuf_t));
    if (!sub)
    {
        return NULL;
    }

    sub->ptr = (unsigned char *)malloc((size_t)size);
    if (!sub->ptr)
    {
        free(sub);
        return NULL;
    }

    sub->total_size = size;
    sub->current_len = 0;
    return sub;
}

static void swap_sub_buf(DoubleBuf_t *buf)
{
    pthread_mutex_lock(&buf->write_lock);
    int temp = buf->read_index;
    buf->read_index = buf->write_index;
    buf->write_index = temp;
    pthread_mutex_unlock(&buf->write_lock);
}

DoubleBuf_t *double_buf_init(int sub_buf_size)
{
    if (sub_buf_size <= 0)
    {
        return NULL;
    }

    DoubleBuf_t *buf = (DoubleBuf_t *)malloc(sizeof(DoubleBuf_t));
    if (!buf)
    {
        return NULL;
    }

    buf->sub_bufs[0] = sub_buf_create(sub_buf_size);
    buf->sub_bufs[1] = sub_buf_create(sub_buf_size);
    if (!buf->sub_bufs[0] || !buf->sub_bufs[1])
    {
        if (buf->sub_bufs[0]) { free(buf->sub_bufs[0]->ptr); free(buf->sub_bufs[0]); }
        if (buf->sub_bufs[1]) { free(buf->sub_bufs[1]->ptr); free(buf->sub_bufs[1]); }
        free(buf);
        return NULL;
    }

    buf->read_index = 0;
    buf->write_index = 1;
    pthread_mutex_init(&buf->read_lock, NULL);
    pthread_mutex_init(&buf->write_lock, NULL);
    return buf;
}

void double_buf_free(DoubleBuf_t *buf)
{
    if (!buf)
    {
        return;
    }

    pthread_mutex_destroy(&buf->read_lock);
    pthread_mutex_destroy(&buf->write_lock);

    for (int i = 0; i < 2; i++)
    {
        if (buf->sub_bufs[i])
        {
            free(buf->sub_bufs[i]->ptr);
            free(buf->sub_bufs[i]);
        }
    }
    free(buf);
}

int double_buf_write(DoubleBuf_t *buf, const char *data, int data_len)
{
    if (!buf || !data || data_len <= 0 || data_len > 255)
    {
        log_error("写入参数非法或数据长度超限(1~255): %d", data_len);
        return -1;
    }

    pthread_mutex_lock(&buf->write_lock);

    SubBuf_t *wbuf = buf->sub_bufs[buf->write_index];
    if (wbuf->total_size - wbuf->current_len < data_len + 1)
    {
        log_error("双缓冲剩余空间不足，无法写入");
        pthread_mutex_unlock(&buf->write_lock);
        return -1;
    }

    wbuf->ptr[wbuf->current_len] = (unsigned char)data_len;
    memcpy(wbuf->ptr + wbuf->current_len + 1, data, (size_t)data_len);
    wbuf->current_len += data_len + 1;

    pthread_mutex_unlock(&buf->write_lock);
    return 0;
}

int double_buf_read(DoubleBuf_t *buf, char *out_buf, int buf_size)
{
    if (!buf || !out_buf || buf_size <= 0)
    {
        return -1;
    }

    pthread_mutex_lock(&buf->read_lock);

    SubBuf_t *rbuf = buf->sub_bufs[buf->read_index];
    if (rbuf->current_len == 0)
    {
        swap_sub_buf(buf);
        rbuf = buf->sub_bufs[buf->read_index];
        if (rbuf->current_len == 0)
        {
            pthread_mutex_unlock(&buf->read_lock);
            return -1;
        }
    }

    int data_len = rbuf->ptr[0];
    if (buf_size < data_len || rbuf->current_len < data_len + 1)
    {
        log_error("接收缓存不足或帧长度异常: need=%d, cap=%d", data_len, buf_size);
        pthread_mutex_unlock(&buf->read_lock);
        return -1;
    }

    memcpy(out_buf, rbuf->ptr + 1, (size_t)data_len);

    int remain = rbuf->current_len - (data_len + 1);
    if (remain > 0)
    {
        memmove(rbuf->ptr, rbuf->ptr + 1 + data_len, (size_t)remain);
    }
    rbuf->current_len = remain;

    pthread_mutex_unlock(&buf->read_lock);
    return data_len;
}