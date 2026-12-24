#include "../src/comm/mqtt_client.h"
#include "../thirdparty/log/log.h"
#include <unistd.h>

int app_mqtt_recv(const char *json)
{
    log_debug("准备处理收到的远程消息数据: %s", json);
    return 0;
}

int main(void)
{

    mqtt_client_init();

    mqtt_client_set_recv_cb(app_mqtt_recv);

    mqtt_client_publish("{\"conn_type\":1,\"id\":\"5858\",\"msg\":\"61626364\"}");

    sleep(20); // 休眠20s

    mqtt_client_close();

    return 0;
}