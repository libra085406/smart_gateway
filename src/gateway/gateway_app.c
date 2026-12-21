#include "gateway_app.h"
#include "device_bridge.h"
#include "../config.h"
#include "../comm/ble_mesh.h"
#include "../../thirdparty/log/log.h"
#include <signal.h>
#include <unistd.h>

// 信号安全标志位：收到 SIGINT/SIGTERM 后置 0，通知主循环退出并执行资源清理
static volatile sig_atomic_t is_running = 1;

static void on_exit_signal(int sig)
{
    (void)sig;
    is_running = 0;
}

int gateway_app_run(void)
{
    // 注册退出信号（Ctrl+C 或 daemon 下发的 kill/SIGTERM）
    signal(SIGINT, on_exit_signal);
    signal(SIGTERM, on_exit_signal);

    // 1. 初始化设备桥接层（打开串口、创建双缓冲、线程池、MQTT 连接）
    Device_t *device = device_bridge_init(GW_DEVICE_FILE);
    if (!device)
    {
        log_error("设备桥接初始化失败，app 退出");
        return -1;
    }

    // 2. 初始化蓝牙/串口驱动并向 device 注册 pre_write / post_read 协议钩子
    if (ble_mesh_init(device) != 0)
    {
        log_error("南向通信驱动初始化失败，app 退出");
        device_bridge_close();
        return -1;
    }

    // 3. 启动收发线程与 MQTT 回调，开始数据转发
    if (device_bridge_start() != 0)
    {
        log_error("启动桥接服务失败，app 退出");
        device_bridge_close();
        return -1;
    }

    // 主线程挂起保活，等待退出信号
    while (is_running)
    {
        sleep(1);
    }

    // 收到退出信号后统一优雅释放所有资源
    device_bridge_close();
    return 0;
}