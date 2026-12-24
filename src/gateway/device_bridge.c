#define _GNU_SOURCE // 暴露 usleep 等接口
#include "device_bridge.h"
#include "../base/thread_pool.h"
#include "../base/utils.h"
#include "../comm/mqtt_client.h"
#include "../comm/msg_codec.h"
#include "../../thirdparty/log/log.h"
#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BRIDGE_BUF_SIZE     1024 // 上/下行单个子缓冲区容量（字节）
#define BRIDGE_WORKER_COUNT 5    // 线程池工作线程数
#define WRITE_INTERVAL_MS   200  // 蓝牙/串口两次发送最小间隔（ms），防模块丢包（兼容 JDY-24M）
static Device_t *g_device = NULL;

// ----------------------------------- 上行链路（串口 -> MQTT） -----------------------------------

/**
 * @brief 线程池异步任务：从上行缓冲取一帧内部二进制消息，转 JSON 并发布到 MQTT
 */
static int send_msg_task(void *arg)
{
    (void)arg;
    if (!g_device)
    {
        return -1;
    }

    char bin_buf[128];
    int bin_len = double_buf_read(g_device->up_buffer, bin_buf, sizeof(bin_buf));
    if (bin_len <= 0)
    {
        return -1;
    }

    char *json = msg_codec_bin_to_json(bin_buf, bin_len);
    if (!json)
    {
        return -1;
    }

    int ret = mqtt_client_publish(json);
    free(json);
    return ret;
}

/**
 * @brief 串口读线程入口：持续读取硬件数据 -> 拆包 -> 写入上行双缓冲 -> 投递异步发送任务
 */
static void *read_thread_routine(void *arg)
{
    (void)arg;
    char io_buf[128];

    while (g_device && g_device->is_running)
    {
        ssize_t n = read(g_device->fd, io_buf, sizeof(io_buf));
        if (n == 0)
        {
            // 普通文件模拟模式下读到 EOF 会立即返回 0，休眠 50ms 防止 CPU 100% 空转
            usleep(50 * 1000);
            continue;
        }
        if (n < 0)
        {
            usleep(50 * 1000);
            continue;
        }

        int msg_len = (int)n;
        log_debug("设备读入原始数据: %d 字节", msg_len);

        // 若挂载了协议驱动（如 ble_mesh），执行滑窗拆包与格式转换
        if (g_device->post_read)
        {
            msg_len = g_device->post_read(io_buf, msg_len);
        }

        if (msg_len > 0)
        {
            // 先落入上行双缓冲，再交由线程池异步发往 MQTT，避免网络 I/O 阻塞串口接收
            if (double_buf_write(g_device->up_buffer, io_buf, msg_len) == 0)
            {
                thread_pool_add_task(send_msg_task, NULL);
            }
        }
    }
    return NULL;
}

// ----------------------------------- 下行链路（MQTT -> 串口） -----------------------------------

/**
 * @brief 线程池异步任务：从下行缓冲取一帧消息，封包后按限速写入串口设备
 */
static int write_device_task(void *arg)
{
    Device_t *dev = (Device_t *)arg;
    if (!dev)
    {
        return -1;
    }

    char io_buf[128];
    int data_len = double_buf_read(dev->down_buffer, io_buf, sizeof(io_buf));
    if (data_len <= 0)
    {
        return -1;
    }

    // 若挂载了协议驱动（如 ble_mesh），将内部二进制帧封装为 AT+MESH 串口帧
    if (dev->pre_write)
    {
        data_len = dev->pre_write(io_buf, data_len);
        if (data_len <= 0)
        {
            return -1;
        }
    }

    // 多个工作线程可能并发执行写任务，加锁保证串口帧不交错且 200ms 限速严格生效
    pthread_mutex_lock(&dev->write_lock);

    long now = utils_get_time_ms();
    long elapsed = now - dev->last_write_time;
    if (dev->last_write_time > 0 && elapsed < WRITE_INTERVAL_MS)
    {
        usleep((useconds_t)((WRITE_INTERVAL_MS - elapsed) * 1000));
    }

    ssize_t written = write(dev->fd, io_buf, (size_t)data_len);
    dev->last_write_time = utils_get_time_ms();

    pthread_mutex_unlock(&dev->write_lock);

    if (written != data_len)
    {
        log_error("写入设备失败 (expected=%d, written=%zd)", data_len, written);
        return -1;
    }

    log_debug("写入设备成功: %d 字节", data_len);
    return 0;
}

/**
 * @brief MQTT 下行消息回调（运行在 Paho 后台线程中）
 *        快速完成 JSON 解码并入队后即返回，避免耗时串口 I/O 阻塞 MQTT 心跳与收包
 */
static int on_mqtt_recv(const char *json)
{
    if (!g_device || !json)
    {
        return -1;
    }

    char bin_buf[128];
    int bin_len = msg_codec_json_to_bin(json, bin_buf, sizeof(bin_buf));
    if (bin_len <= 0)
    {
        return -1;
    }

    if (double_buf_write(g_device->down_buffer, bin_buf, bin_len) != 0)
    {
        return -1;
    }

    return thread_pool_add_task(write_device_task, g_device);
}

// ----------------------------------- 生命周期管理 -----------------------------------

Device_t *device_bridge_init(const char *filename)
{
    if (!filename)
    {
        return NULL;
    }
    if (g_device != NULL)
    {
        return g_device; // 单例保护，避免重复初始化
    }

    // calloc 自动将所有字段清零（包括 is_running、last_write_time 与回调指针）
    Device_t *dev = (Device_t *)calloc(1, sizeof(Device_t));
    if (!dev)
    {
        return NULL;
    }

    dev->filename = filename;
    // 真实硬件节点(/dev/...)绝不自动创建普通文件，且加 O_NOCTTY 防止串口成为进程的控制终端
    // 其余模拟路径（如 ./gateway_serial、/tmp/...）则带 O_CREAT 自动创建，方便无硬件调试
    if (strncmp(filename, "/dev/", 5) == 0)
    {
        dev->fd = open(filename, O_RDWR | O_NOCTTY);
    }
    else
    {
        dev->fd = open(filename, O_RDWR | O_CREAT, 0644);
    }

    if (dev->fd < 0)
    {
        log_error("打开设备文件失败: %s", filename);
        free(dev);
        return NULL;
    }

    dev->up_buffer = double_buf_init(BRIDGE_BUF_SIZE);
    dev->down_buffer = double_buf_init(BRIDGE_BUF_SIZE);
    if (!dev->up_buffer || !dev->down_buffer)
    {
        log_error("初始化双缓冲失败");
        goto err_buf;
    }

    if (thread_pool_init(BRIDGE_WORKER_COUNT) != 0)
    {
        log_error("初始化线程池失败");
        goto err_buf;
    }

    if (mqtt_client_init() != 0)
    {
        log_error("初始化 MQTT 客户端失败");
        goto err_pool;
    }

    pthread_mutex_init(&dev->write_lock, NULL);
    dev->is_running = 0;
    g_device = dev;
    return g_device;

// Linux 内核风格的 goto 分级回滚：按初始化逆序清理，避免半途失败导致资源泄漏
err_pool:
    thread_pool_destroy();
err_buf:
    double_buf_free(dev->up_buffer);
    double_buf_free(dev->down_buffer);
    close(dev->fd);
    free(dev);
    return NULL;
}

int device_bridge_start(void)
{
    if (!g_device)
    {
        return -1;
    }
    if (g_device->is_running)
    {
        return 0;
    }

    g_device->is_running = 1;
    mqtt_client_set_recv_cb(on_mqtt_recv);

    if (pthread_create(&g_device->read_thread, NULL, read_thread_routine, NULL) != 0)
    {
        log_error("创建设备读线程失败");
        g_device->is_running = 0;
        return -1;
    }

    log_info("网关桥接服务已启动 (%s)", g_device->filename);
    return 0;
}

void device_bridge_close(void)
{
    if (!g_device)
    {
        return;
    }

    // 1. 先断开 MQTT，停止接收新的下行消息并阻止新的下行任务入队
    mqtt_client_close();

    // 2. 停止串口读线程（read/usleep 均为取消点，由 pthread_cancel 唤醒退出），断掉上行输入
    if (g_device->is_running)
    {
        g_device->is_running = 0;
        pthread_cancel(g_device->read_thread);
        pthread_join(g_device->read_thread, NULL);
    }

    // 3. 安全排空并销毁线程池，确保不再有工作线程访问双缓冲与 fd
    thread_pool_destroy();

    // 4. 所有线程退出后再释放底层串口、双缓冲与互斥锁，避免释放后访问（UAF）
    close(g_device->fd);
    double_buf_free(g_device->up_buffer);
    double_buf_free(g_device->down_buffer);
    pthread_mutex_destroy(&g_device->write_lock);

    free(g_device);
    g_device = NULL;
    log_info("网关桥接服务已安全关闭");
}