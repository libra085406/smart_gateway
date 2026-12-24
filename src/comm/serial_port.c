#define _GNU_SOURCE // 暴露 cfsetspeed、cfmakeraw 等 BSD/GNU 扩展串口函数
#include "serial_port.h"
#include "../../thirdparty/log/log.h"

int serial_port_set_baudrate(int fd, SerialBaud_t baud)
{
    struct termios attr;
    if (fd < 0 || tcgetattr(fd, &attr) != 0)
    {
        log_error("读取串口属性失败");
        return -1;
    }

    // 同时配置输入和输出波特率，TCSANOW 使其立即生效
    cfsetspeed(&attr, baud);
    if (tcsetattr(fd, TCSANOW, &attr) != 0)
    {
        log_error("设置串口波特率失败");
        return -1;
    }
    return 0;
}

int serial_port_set_parity(int fd, SerialParity_t parity)
{
    struct termios attr;
    if (fd < 0 || tcgetattr(fd, &attr) != 0)
    {
        return -1;
    }

    // 先清零校验相关位，再按位或写入目标校验模式
    attr.c_cflag &= ~(PARENB | PARODD);
    attr.c_cflag |= parity;
    if (tcsetattr(fd, TCSANOW, &attr) != 0)
    {
        log_error("设置串口校验位失败");
        return -1;
    }
    return 0;
}

int serial_port_set_stopbit(int fd, SerialStopBit_t stopbit)
{
    struct termios attr;
    if (fd < 0 || tcgetattr(fd, &attr) != 0)
    {
        return -1;
    }

    attr.c_cflag &= ~CSTOPB;
    attr.c_cflag |= stopbit;
    if (tcsetattr(fd, TCSANOW, &attr) != 0)
    {
        log_error("设置串口停止位失败");
        return -1;
    }
    return 0;
}

int serial_port_set_block(int fd, int is_block)
{
    struct termios attr;
    if (fd < 0 || tcgetattr(fd, &attr) != 0)
    {
        return -1;
    }

    // 仅在非规范模式（Raw）下生效，VTIME 单位为 0.1 秒
    if (is_block)
    {
        attr.c_cc[VMIN] = 1;  // 至少读到 1 字节才返回
        attr.c_cc[VTIME] = 0; // 无数据时永久阻塞等待
    }
    else
    {
        attr.c_cc[VMIN] = 0;  // 读到 0 字节也允许返回
        attr.c_cc[VTIME] = 2; // 最长等待 2 * 100ms = 200ms 后超时返回
    }

    if (tcsetattr(fd, TCSANOW, &attr) != 0)
    {
        log_error("设置串口阻塞模式失败");
        return -1;
    }
    return 0;
}

int serial_port_set_raw(int fd)
{
    struct termios attr;
    if (fd < 0 || tcgetattr(fd, &attr) != 0)
    {
        return -1;
    }

    // 关闭规范模式/回显/换行转换，确保二进制字节（如 0x0A、0x0D、0x11）原样透传
    cfmakeraw(&attr);
    attr.c_cflag |= (CLOCAL | CREAD); // 忽略调制解调器状态线并开启串口接收器
    if (tcsetattr(fd, TCSANOW, &attr) != 0)
    {
        log_error("设置串口原始模式失败");
        return -1;
    }
    return 0;
}

int serial_port_flush(int fd)
{
    if (fd < 0)
    {
        return -1;
    }
    return tcflush(fd, TCIOFLUSH);
}

int serial_port_init(int fd, SerialBaud_t baud)
{
    // 必须先设原始模式，再配波特率/校验/停止位，防止 cfmakeraw 覆盖 c_cflag 中的校验位/数据位设置
    if (serial_port_set_raw(fd) != 0 ||
        serial_port_set_baudrate(fd, baud) != 0 ||
        serial_port_set_parity(fd, SERIAL_PARITY_NONE) != 0 ||
        serial_port_set_stopbit(fd, SERIAL_STOP_1) != 0 ||
        serial_port_flush(fd) != 0)
    {
        log_error("串口初始化失败");
        return -1;
    }
    log_debug("串口初始化成功");
    return 0;
}