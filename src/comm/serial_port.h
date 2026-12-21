#ifndef __SERIAL_PORT_H
#define __SERIAL_PORT_H

#include <termios.h>

/**
 * @brief 支持的串口波特率枚举（直接映射到 termios 宏）
 */
typedef enum
{
    SERIAL_BAUD_9600 = B9600,
    SERIAL_BAUD_115200 = B115200,
} SerialBaud_t;

/**
 * @brief 串口校验位枚举（对应 termios.c_cflag 标志位）
 */
typedef enum
{
    SERIAL_PARITY_NONE = 0,               // 无校验
    SERIAL_PARITY_ODD = PARENB | PARODD,  // 奇校验
    SERIAL_PARITY_EVEN = PARENB,          // 偶校验
} SerialParity_t;

/**
 * @brief 串口停止位枚举
 */
typedef enum
{
    SERIAL_STOP_1 = 0,      // 1 位停止位
    SERIAL_STOP_2 = CSTOPB, // 2 位停止位
} SerialStopBit_t;

/**
 * @brief 一键初始化串口为 Raw 原始模式、8N1、指定波特率并清空收发缓存
 * @param fd   open() 返回的串口文件描述符
 * @param baud 目标波特率
 * @return 成功返回 0，失败返回 -1
 */
int serial_port_init(int fd, SerialBaud_t baud);

/**
 * @brief 设置串口输入/输出波特率
 */
int serial_port_set_baudrate(int fd, SerialBaud_t baud);

/**
 * @brief 设置串口奇偶校验位
 */
int serial_port_set_parity(int fd, SerialParity_t parity);

/**
 * @brief 设置串口停止位
 */
int serial_port_set_stopbit(int fd, SerialStopBit_t stopbit);

/**
 * @brief 设置串口读取模式（阻塞 / 带超时非阻塞）
 * @param fd       串口文件描述符
 * @param is_block 非 0 为阻塞读（VMIN=1, VTIME=0），0 为 200ms 超时返回（VMIN=0, VTIME=2）
 * @return 成功返回 0，失败返回 -1
 */
int serial_port_set_block(int fd, int is_block);

/**
 * @brief 将串口设置为原始二进制模式（关闭回显、行缓冲与特殊控制字符转义）
 */
int serial_port_set_raw(int fd);

/**
 * @brief 清空内核串口驱动的输入和输出缓冲区（TCIOFLUSH）
 */
int serial_port_flush(int fd);

#endif