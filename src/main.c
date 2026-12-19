#include "daemon_main.h"
#include "gateway_app.h"
#include "log/log.h"
#include "ota_manager.h"
#include <stdio.h>
#include <string.h>

static void print_usage(const char *prog)
{
    printf("用法: %s <app | daemon | ota | ota-once | version>\n", prog);
}

int main(int argc, char const *argv[])
{
    if (argc < 2)
    {
        print_usage(argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "app") == 0)
    {
        return gateway_app_run() == 0 ? 0 : 1;
    }
    if (strcmp(argv[1], "daemon") == 0)
    {
        return daemon_main_run() == 0 ? 0 : 1;
    }
    if (strcmp(argv[1], "ota") == 0)
    {
        return ota_manager_run_loop() == 0 ? 0 : 1;
    }
    if (strcmp(argv[1], "ota-once") == 0)
    {
        return ota_manager_check_once() == 0 ? 0 : 1;
    }
    if (strcmp(argv[1], "version") == 0)
    {
        ota_manager_print_version();
        return 0;
    }

    log_error("未知参数: %s", argv[1]);
    print_usage(argv[0]);
    return 1;
}