#ifndef __UTILS_H
#define __UTILS_H

#include <stdint.h>
#include <inttypes.h>

/**
 * @brief 获取单调递增时间戳（毫秒，不受系统时间跳变影响）
 * @return 成功返回毫秒时间戳，失败返回 -1
 */
int64_t utils_get_time_ms(void);

/**
 * @brief 字节数组转大写十六进制字符串（调用方需 free 返回值）
 * @param bytes 字节数组
 * @param len   字节长度
 * @return 十六进制字符串，失败返回 NULL
 */
char *utils_bytes_to_hex(const char *bytes, int len);

/**
 * @brief 十六进制字符串转字节数组（调用方需 free 返回值）
 * @param hex     十六进制字符串（长度须为正偶数）
 * @param out_len 输出实际字节长度
 * @return 字节数组，失败返回 NULL
 */
char *utils_hex_to_bytes(const char *hex, int *out_len);

#endif