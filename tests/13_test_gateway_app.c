#include "../src/gateway/gateway_app.h"
#include "../src/config.h"
#include "../thirdparty/log/log.h"

int main(void)
{
    log_info("开始测试 gateway_app，当前设备路径: %s", GW_DEVICE_FILE);
    log_info("运行中可按 Ctrl+C (SIGINT) 或在另一终端执行 kill -TERM 验证优雅退出");

    int ret = gateway_app_run();
    if (ret != 0)
    {
        log_error("gateway_app 初始化失败或异常退出，返回值: %d", ret);
        return -1;
    }

    log_info("gateway_app 已优雅退出并释放资源");
    return 0;
}