#include "daemon/daemon_main.h"
#include "gateway/gateway_app.h"
#include "ota/ota_manager.h"
#include "../thirdparty/log/log.h"
#include <stdio.h>
#include <string.h>

/**
 * @brief 打印命令行使用说明
 * @param prog 当前可执行文件名（argv[0]）
 */
static void print_usage(const char *prog)
{
    printf("用法: %s <app | daemon | ota | ota-once | version>\n", prog);
}

/**
 * @brief SmartGateway 统一入口（单二进制多子命令架构）
 * @note  所有角色打包进同一个可执行文件，通过 argv[1] 分流：
 *        - 方便守护进程通过 fork + execv 拉起自身（分别传入 "app" 和 "ota"）
 *        - 方便 OTA 升级时只需下载替换单个二进制文件
 *        各模块返回值统一归一化为标准 Linux 进程退出码（0 成功，1 失败，避免 -1 截断为 255）
 */
int main(int argc, char const *argv[])
{
    if (argc < 2)
    {
        print_usage(argv[0]);
        return 1;
    }

    // 网关主业务进程（串口/蓝牙 <-> MQTT 双向数据转发）
    if (strcmp(argv[1], "app") == 0)
    {
        return gateway_app_run() == 0 ? 0 : 1;
    }

    // 守护进程（后台化运行，自动拉起并监控 app 和 ota 子进程）
    if (strcmp(argv[1], "daemon") == 0)
    {
        return daemon_main_run() == 0 ? 0 : 1;
    }

    // OTA 常驻巡检进程（每 24 小时检查一次固件更新）
    if (strcmp(argv[1], "ota") == 0)
    {
        return ota_manager_run_loop() == 0 ? 0 : 1;
    }

    // OTA 单次检查模式（立即执行一次版本比对、下载与 SHA1 校验，用于手动测试）
    if (strcmp(argv[1], "ota-once") == 0)
    {
        return ota_manager_check_once() == 0 ? 0 : 1;
    }

    // 打印当前固件版本号并退出
    if (strcmp(argv[1], "version") == 0)
    {
        ota_manager_print_version();
        return 0;
    }

    log_error("未知参数: %s", argv[1]);
    print_usage(argv[0]);
    return 1;
}