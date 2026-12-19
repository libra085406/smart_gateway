#define _GNU_SOURCE
#include "device_bridge.h"
#include "log/log.h"
#include "mqtt_client.h"
#include "msg_codec.h"
#include "thread_pool.h"
#include "utils.h"
#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BRIDGE_BUF_SIZE      1024
#define BRIDGE_WORKER_COUNT  5
#define WRITE_INTERVAL_MS    200

static Device_t *g_device = NULL;

// ----------------------------------- 上行链路（串口 -> MQTT） -----------------------------------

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

static void *read_thread_routine(void *arg)
{
    (void)arg;
    char io_buf[128];

    while (g_device && g_device->is_running)
    {
        ssize_t n = read(g_device->fd, io_buf, sizeof(io_buf));
        if (n == 0)
        {
            // 普通文件模拟模式下读到 EOF，短暂休眠防止 CPU 100% 空转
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

        if (g_device->post_read)
        {
            msg_len = g_device->post_read(io_buf, msg_len);
        }

        if (msg_len > 0)
        {
            if (double_buf_write(g_device->up_buffer, io_buf, msg_len) == 0)
            {
                thread_pool_add_task(send_msg_task, NULL);
            }
        }
    }
    return NULL;
}

// ----------------------------------- 下行链路（MQTT -> 串口） -----------------------------------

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

    if (dev->pre_write)
    {
        data_len = dev->pre_write(io_buf, data_len);
        if (data_len <= 0)
        {
            return -1;
        }
    }

    // 加锁保证串口写入顺序与 200ms 限速严格生效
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
        return g_device;
    }

    Device_t *dev = (Device_t *)calloc(1, sizeof(Device_t));
    if (!dev)
    {
        return NULL;
    }

    dev->filename = filename;
    // 真实硬件节点(/dev/...)绝不自动创建普通文件；模拟路径(/tmp/...)自动创建方便测试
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

    // 1. 先断开 MQTT，停止接收新的下行消息
    mqtt_client_close();

    // 2. 停止读线程，断掉上行数据输入
    if (g_device->is_running)
    {
        g_device->is_running = 0;
        pthread_cancel(g_device->read_thread);
        pthread_join(g_device->read_thread, NULL);
    }

    // 3. 安全排空并销毁线程池
    thread_pool_destroy();

    // 4. 释放底层串口、双缓冲与锁
    close(g_device->fd);
    double_buf_free(g_device->up_buffer);
    double_buf_free(g_device->down_buffer);
    pthread_mutex_destroy(&g_device->write_lock);

    free(g_device);
    g_device = NULL;
    log_info("网关桥接服务已安全关闭");
}