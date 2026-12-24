#include "../src/config.h"
#include "../src/gateway/gateway_app.h"
#include "../src/daemon/daemon_main.h"
#include "../src/ota/ota_manager.h"
#include "../thirdparty/log/log.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char const *argv[])
{
    if (argc < 2)
    {
        log_error("至少要有一个参数，请输入: app | ota | daemon | version");
        return -1;
    }

    if (strcmp(argv[1], "app") == 0)
    {
        return gateway_app_run();
    }
    else if (strcmp(argv[1], "ota") == 0)
    {
        ota_manager_run_loop();
        return 0;
    }
    else if (strcmp(argv[1], "daemon") == 0)
    {
        return daemon_main_run();
    }
    else if (strcmp(argv[1], "version") == 0)
    {
        printf("SmartGateway 版本: %d.%d.%d\n",
               GW_VERSION_MAJOR, GW_VERSION_MINOR, GW_VERSION_PATCH);
        return 0;
    }
    else
    {
        log_error("参数错误: %s，请输入 app | ota | daemon | version", argv[1]);
        return -1;
    }
}