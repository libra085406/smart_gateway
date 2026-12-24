#include "../thirdparty/log/log.h"
#include "../src/base/utils.h"
#include "../src/comm/msg_codec.h"
#include <stdlib.h>

int main(void)
{
    // 1. JSON 转内部二进制帧
    const char *json_str = "{\"conn_type\":1,\"id\":\"5858\",\"msg\":\"61626364\"}";
    log_debug("JSON 消息: %s", json_str);
    char buff[100];

    int bin_len = msg_codec_json_to_bin(json_str, buff, sizeof(buff));
    if (bin_len < 0)
    {
        log_error("JSON 转二进制失败");
        return -1;
    }
    log_debug("buf: %.*s, 长度: %d", bin_len, buff, bin_len);

    // 2. 内部二进制帧转回 JSON
    char *json = msg_codec_bin_to_json(buff, bin_len);
    if (!json)
    {
        log_error("二进制转 JSON 失败");
        return -1;
    }
    log_debug("JSON 消息: %s", json);

    // 释放堆内存
    free(json);

    return 0;
}