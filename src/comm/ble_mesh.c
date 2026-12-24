#define _GNU_SOURCE // 暴露 usleep 等接口
#include "ble_mesh.h"
#include "serial_port.h"
#include "../config.h"
#include "../../thirdparty/log/log.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// 默认编译兜底宏（实际值通常在 ../config.h 中配置）
#ifndef GW_ENABLE_BLE_AT_INIT
#define GW_ENABLE_BLE_AT_INIT 0
#endif

#ifndef GW_BLE_NETID
#define GW_BLE_NETID "1234"
#endif

#ifndef GW_BLE_MADDR
#define GW_BLE_MADDR "0102"
#endif

#define BLE_READ_BUF_SIZE 1024 // 串口接收滑窗缓存大小
#define BLE_MIN_FRAME_LEN 8    // 最小完整帧：2B头(F1 DD) + 1B长度 + 2B源地址 + 2B目标地址 + 至少1B载荷
#define BLE_MAX_PAYLOAD   12   // JDY-24M 单帧最大业务载荷字节数

// 静态接收滑窗缓冲（用于跨多次 read 拼接半包与处理粘包）
static unsigned char read_buf[BLE_READ_BUF_SIZE];
static int read_buf_len = 0;
static const unsigned char BLE_FRAME_HEAD[2] = {0xF1, 0xDD};

/**
 * @brief 丢弃滑窗缓存头部 count 字节，并将剩余数据前移
 */
static void discard_read_buf(int count)
{
    if (count <= 0)
    {
        return;
    }
    if (count >= read_buf_len)
    {
        read_buf_len = 0;
        return;
    }
    memmove(read_buf, read_buf + count, (size_t)(read_buf_len - count));
    read_buf_len -= count;
}

/**
 * @brief 发送单条 AT 指令并等待 JDY-24M 返回 "OK\r\n"
 */
static int send_at_cmd(int fd, const char *cmd)
{
    size_t len = strlen(cmd);
    if (write(fd, cmd, len) != (ssize_t)len)
    {
        log_error("发送 AT 指令失败: %s", cmd);
        return -1;
    }

    // 给蓝牙模块留出 50ms 指令解析与应答时间
    usleep(50 * 1000);
    char resp[16] = {0};
    ssize_t n = read(fd, resp, sizeof(resp) - 1);
    if (n < 4 || strstr(resp, "OK\r\n") == NULL)
    {
        log_error("未收到有效 AT ACK (read=%zd)", n);
        return -1;
    }
    return 0;
}

int ble_mesh_status(int fd)
{
    return send_at_cmd(fd, "AT\r\n");
}

int ble_mesh_rename(int fd, const char *name)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+NAME%s\r\n", name);
    return send_at_cmd(fd, cmd);
}

int ble_mesh_set_baudrate(int fd, BleBaud_t baud)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+BAUD%c\r\n", (char)baud);
    return send_at_cmd(fd, cmd);
}

int ble_mesh_reset(int fd)
{
    return send_at_cmd(fd, "AT+RESET\r\n");
}

int ble_mesh_set_netid(int fd, const char *net_id)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+NETID%s\r\n", net_id);
    return send_at_cmd(fd, cmd);
}

int ble_mesh_set_mac(int fd, const char *mac)
{
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+MADDR%s\r\n", mac);
    return send_at_cmd(fd, cmd);
}

/**
 * @brief 按设备类型与宏配置执行硬件初始化
 *        自动兼容：普通模拟文件 / 串口透传(USB UART 或 JDY-31 rfcomm) / 真 JDY-24M Mesh
 */
static int init_hardware(int fd)
{
    // 1. 若打开的是普通文件（如 /tmp/gateway_serial），跳过 termios 与 AT 初始化
    if (!isatty(fd))
    {
        log_info("检测到非 TTY 设备，进入无硬件模拟模式（跳过 termios 与 AT 握手）");
        return 0;
    }

#if !GW_ENABLE_BLE_AT_INIT
    // 2. 透传模式（USB 串口直连或 JDY-31 虚拟串口 /dev/rfcomm0）：配成 115200 8N1 Raw 阻塞模式
    if (serial_port_init(fd, SERIAL_BAUD_115200) != 0 ||
        serial_port_set_block(fd, 1) != 0 ||
        serial_port_flush(fd) != 0)
    {
        return -1;
    }
    log_info("串口/蓝牙透传模式就绪 (Raw 阻塞，已跳过 JDY-24M AT 握手)");
    return 0;
#else
    // 3. 真实 JDY-24M 模式：出厂默认 9600，先用 200ms 超时读探测并升速至 115200
    if (serial_port_init(fd, SERIAL_BAUD_9600) != 0 ||
        serial_port_set_block(fd, 0) != 0 ||
        serial_port_flush(fd) != 0)
    {
        return -1;
    }

    // 若 9600 握手成功，下发改波特率与复位指令；若此前已是 115200 则此处超时跳过
    if (ble_mesh_status(fd) == 0)
    {
        ble_mesh_set_baudrate(fd, BLE_BAUD_115200);
        ble_mesh_reset(fd);
        sleep(2); // 等待模块重启完成
    }

    // 切换主机串口至 115200 并再次验证蓝牙在线状态
    if (serial_port_set_baudrate(fd, SERIAL_BAUD_115200) != 0 ||
        serial_port_flush(fd) != 0 ||
        ble_mesh_status(fd) != 0)
    {
        log_error("JDY-24M 蓝牙初始化失败");
        return -1;
    }

    // 配置组网参数后切回阻塞读模式，供读线程稳定阻塞等待数据
    ble_mesh_set_netid(fd, GW_BLE_NETID);
    ble_mesh_set_mac(fd, GW_BLE_MADDR);
    serial_port_set_block(fd, 1);
    serial_port_flush(fd);
    log_info("JDY-24M 蓝牙 Mesh 初始化成功 (NETID=%s, MADDR=%s)", GW_BLE_NETID, GW_BLE_MADDR);
    return 0;
#endif
}

int ble_mesh_init(Device_t *device)
{
    if (!device || device->fd < 0)
    {
        return -1;
    }
    read_buf_len = 0;
    // 向设备桥接层注册蓝牙专属的写前封包、读后拆包回调
    device->pre_write = ble_mesh_pre_write;
    device->post_read = ble_mesh_post_read;
    return init_hardware(device->fd);
}

/*
 * 输入 data: [conn_type(1B)][id_len(1B)][msg_len(1B)][id(2B)][msg(1..12B)]（函数内不校验 conn_type）
 * 输出 data: "AT+MESH\0"(8B) + dst_maddr(2B) + msg(1..12B) + "\r\n"(2B)
 * 注：调用方传入的 data 缓冲区容量需 >= 32 字节
 */
int ble_mesh_pre_write(char *data, int data_len)
{
    if (!data || data_len < 6)
    {
        log_error("下行数据长度非法: %d", data_len);
        return -1;
    }

    // 强转 unsigned char 防止长度 >= 128 时被当作负数
    int id_len = (unsigned char)data[1];
    int msg_len = (unsigned char)data[2];
    if (id_len != 2 || msg_len <= 0 || msg_len > BLE_MAX_PAYLOAD || data_len < 3 + id_len + msg_len)
    {
        log_error("蓝牙封包参数异常: id_len=%d, msg_len=%d, data_len=%d", id_len, msg_len, data_len);
        return -1;
    }

    int frame_len = 8 + 2 + msg_len + 2;
    char frame[32];
    memcpy(frame, "AT+MESH", 8);             // 含字符串结束符 '\0' 共 8 字节（JDY-24M 协议要求）
    memcpy(frame + 8, data + 3, 2);          // 对端目标 MADDR
    memcpy(frame + 10, data + 5, (size_t)msg_len);
    memcpy(frame + 10 + msg_len, "\r\n", 2); // 固定帧尾

    memcpy(data, frame, (size_t)frame_len);
    return frame_len;
}

/*
 * 输入串口帧: F1 DD [len(5..16)] [src(2B)] [dst(2B)] [msg(1..12B)]
 * 输出 data:  [conn_type=1][id_len=2][msg_len][src(2B)][msg]
 */
int ble_mesh_post_read(char *data, int data_len)
{
    if (!data || data_len <= 0)
    {
        return 0;
    }

    // 防止异常噪声数据撑爆滑窗缓存
    if (data_len > BLE_READ_BUF_SIZE)
    {
        log_warn("单次串口读入过大(%dB)，丢弃旧缓存", data_len);
        read_buf_len = 0;
        return 0;
    }
    if (read_buf_len + data_len > BLE_READ_BUF_SIZE)
    {
        log_warn("蓝牙接收缓存已满，清空残留数据");
        read_buf_len = 0;
    }

    // 将本次串口数据追加到滑窗尾部
    memcpy(read_buf + read_buf_len, data, (size_t)data_len);
    read_buf_len += data_len;

    while (read_buf_len >= BLE_MIN_FRAME_LEN)
    {
        // 1. 扫描寻找 2 字节帧头 0xF1 0xDD
        int head_pos = -1;
        for (int i = 0; i <= read_buf_len - 2; i++)
        {
            if (read_buf[i] == BLE_FRAME_HEAD[0] && read_buf[i + 1] == BLE_FRAME_HEAD[1])
            {
                head_pos = i;
                break;
            }
        }

        if (head_pos < 0)
        {
            // 未找到帧头：仅保留最后一个字节（防止它刚好是下一帧帧头的 0xF1），其余垃圾字节丢弃
            discard_read_buf(read_buf_len - 1);
            return 0;
        }

        // 丢弃帧头前的无效字节，将帧头对齐到 read_buf[0]
        if (head_pos > 0)
        {
            discard_read_buf(head_pos);
            if (read_buf_len < BLE_MIN_FRAME_LEN)
            {
                return 0;
            }
        }

        // 2. 校验长度字段合法性（2B源地址 + 2B目标地址 + 1~12B业务载荷 = 5~16）
        int body_len = read_buf[2];
        if (body_len < 5 || body_len > 4 + BLE_MAX_PAYLOAD)
        {
            log_warn("检测到非法帧长 %d，跳过伪帧头", body_len);
            discard_read_buf(2); // 跳过这 2 字节伪帧头后继续向后搜寻
            continue;
        }

        int frame_len = 3 + body_len;
        if (read_buf_len < frame_len)
        {
            // 半包：当前缓存不够一帧，返回 0 等待下一次 read 补齐
            return 0;
        }

        // 3. 提取完整帧并转为网关内部二进制格式
        int msg_len = body_len - 4;
        data[0] = 1;                             // conn_type = 1 (BLE)
        data[1] = 2;                             // id_len = 2
        data[2] = (char)msg_len;                 // msg_len
        memcpy(data + 3, read_buf + 3, 2);       // 发送方 MADDR
        memcpy(data + 5, read_buf + 7, (size_t)msg_len);

        // 从滑窗移除已解析的一帧（若有粘包，剩余字节留在滑窗内供下次提取）
        discard_read_buf(frame_len);
        return 5 + msg_len;
    }

    return 0;
}