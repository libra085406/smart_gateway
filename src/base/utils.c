#define _POSIX_C_SOURCE 200809L // 启用 POSIX.1-2008 特性，暴露 clock_gettime 与 CLOCK_MONOTONIC
#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int64_t utils_get_time_ms(void)
{
    struct timespec ts;
    // 使用单调时钟，避免系统校时导致时间间隔计算跳变
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
    {
        return -1;
    }
    // 强转 64 位并使用 LL 后缀，防止 32 位系统毫秒数溢出
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)ts.tv_nsec / 1000000LL;
}

char *utils_bytes_to_hex(const char *bytes, int len)
{
    if (!bytes || len <= 0)
    {
        return NULL;
    }

    char *hex = (char *)malloc((size_t)len * 2 + 1);
    if (!hex)
    {
        return NULL;
    }

    for (int i = 0; i < len; i++)
    {
        // 强转 unsigned char，防止负数 char 符号扩展（如 0xFF 变成 FFFFFFFF）
        sprintf(hex + i * 2, "%02X", (unsigned char)bytes[i]);
    }
    hex[len * 2] = '\0';
    return hex;
}

char *utils_hex_to_bytes(const char *hex, int *out_len)
{
    if (!hex || !out_len)
    {
        return NULL;
    }

    size_t hex_len = strlen(hex);
    if (hex_len == 0 || (hex_len % 2) != 0)
    {
        return NULL;
    }

    int byte_len = (int)(hex_len / 2);
    char *bytes = (char *)malloc((size_t)byte_len + 1);
    if (!bytes)
    {
        return NULL;
    }

    for (int i = 0; i < byte_len; i++)
    {
        unsigned int temp = 0;
        // 用 unsigned int 中转接收 %02X，避免直接写入 char* 造成越界踩内存
        if (sscanf(hex + 2 * i, "%02X", &temp) != 1)
        {
            free(bytes);
            return NULL;
        }
        bytes[i] = (char)temp;
    }
    bytes[byte_len] = '\0';
    *out_len = byte_len;
    return bytes;
}