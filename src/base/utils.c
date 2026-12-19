#define _POSIX_C_SOURCE 200809L
#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

long utils_get_time_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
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