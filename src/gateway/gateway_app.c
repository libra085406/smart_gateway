#include "gateway_app.h"
#include "ble_mesh.h"
#include "config.h"
#include "device_bridge.h"
#include "log/log.h"
#include <signal.h>
#include <unistd.h>

static volatile sig_atomic_t is_running = 1;

static void on_exit_signal(int sig)
{
    (void)sig;
    is_running = 0;
}

int gateway_app_run(void)
{
    signal(SIGINT, on_exit_signal);
    signal(SIGTERM, on_exit_signal);

    Device_t *device = device_bridge_init(GW_DEVICE_FILE);
    if (!device)
    {
        log_error("设备桥接初始化失败，app 退出");
        return -1;
    }

    if (ble_mesh_init(device) != 0)
    {
        log_error("南向通信驱动初始化失败，app 退出");
        device_bridge_close();
        return -1;
    }

    if (device_bridge_start() != 0)
    {
        log_error("启动桥接服务失败，app 退出");
        device_bridge_close();
        return -1;
    }

    while (is_running)
    {
        sleep(1);
    }

    device_bridge_close();
    return 0;
}