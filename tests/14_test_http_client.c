#include "../src/ota/http_client.h"
#include "../thirdparty/log/log.h"
#include "../src/config.h"
#include <stdlib.h>

int main(int argc, char const *argv[])
{
    char *json = http_client_get_json(GW_OTA_URL_FILEINFO);
    log_debug("json:%s", json);

    // 外部调用需要free空间
    free(json);

    int result = http_client_download(GW_OTA_URL_DOWNLOAD, GW_OTA_LOCAL_PATH);
    if (result != 0)
    {
        log_error("download failed");
    }
    log_debug("download success");

    return 0;
}
