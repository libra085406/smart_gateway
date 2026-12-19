#define _GNU_SOURCE
#include "serial_port.h"
#include "log/log.h"

int serial_port_set_baudrate(int fd, SerialBaud_t baud)
{
    struct termios attr;
    if (fd < 0 || tcgetattr(fd, &attr) != 0)
    {
        log_error("读取串口属性失败");
        return -1;
    }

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

    if (is_block)
    {
        attr.c_cc[VMIN] = 1;  // 至少读到 1 字节返回
        attr.c_cc[VTIME] = 0; // 永久等待
    }
    else
    {
        attr.c_cc[VMIN] = 0;  // 读到 0 字节也可返回
        attr.c_cc[VTIME] = 2; // 200ms 超时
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

    cfmakeraw(&attr);
    attr.c_cflag |= (CLOCAL | CREAD); // 忽略调制解调器状态线并开启接收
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
    // 先设原始模式，再配波特率/校验/停止位，防止 cfmakeraw 覆盖后续参数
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