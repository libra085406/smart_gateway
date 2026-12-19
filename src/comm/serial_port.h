#ifndef __SERIAL_PORT_H
#define __SERIAL_PORT_H

#include <termios.h>

typedef enum
{
    SERIAL_BAUD_9600 = B9600,
    SERIAL_BAUD_115200 = B115200,
} SerialBaud_t;

typedef enum
{
    SERIAL_PARITY_NONE = 0,
    SERIAL_PARITY_ODD = PARENB | PARODD,
    SERIAL_PARITY_EVEN = PARENB,
} SerialParity_t;

typedef enum
{
    SERIAL_STOP_1 = 0,
    SERIAL_STOP_2 = CSTOPB,
} SerialStopBit_t;

int serial_port_init(int fd, SerialBaud_t baud);
int serial_port_set_baudrate(int fd, SerialBaud_t baud);
int serial_port_set_parity(int fd, SerialParity_t parity);
int serial_port_set_stopbit(int fd, SerialStopBit_t stopbit);
int serial_port_set_block(int fd, int is_block);
int serial_port_set_raw(int fd);
int serial_port_flush(int fd);

#endif