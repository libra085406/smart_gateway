#include "msg_codec.h"
#include "../base/utils.h"
#include "../../thirdparty/log/log.h"
#include "../../thirdparty/cJSON/cJSON.h"
#include <stdlib.h>
#include <string.h>

char *msg_codec_bin_to_json(const char *bin, int bin_len)
{
    // 至少包含 3 字节帧头：[conn_type][id_len][msg_len]
    if (!bin || bin_len < 3)
    {
        log_error("二进制消息参数非法或长度不足: %d", bin_len);
        return NULL;
    }

    // 强转 unsigned char，防止长度字节 >= 128 时发生负数符号扩展
    int conn_type = (unsigned char)bin[0];
    int id_len = (unsigned char)bin[1];
    int msg_len = (unsigned char)bin[2];

    if (id_len <= 0 || msg_len <= 0 || bin_len < 3 + id_len + msg_len)
    {
        log_error("二进制消息长度校验失败: total=%d, id=%d, msg=%d", bin_len, id_len, msg_len);
        return NULL;
    }

    // 将原始二进制 id 和 msg 转为可见的十六进制字符串，避免 0x00 或非 UTF-8 字节破坏 JSON
    char *id_hex = utils_bytes_to_hex(bin + 3, id_len);
    char *msg_hex = utils_bytes_to_hex(bin + 3 + id_len, msg_len);
    if (!id_hex || !msg_hex)
    {
        free(id_hex);
        free(msg_hex);
        return NULL;
    }

    cJSON *root = cJSON_CreateObject();
    if (!root)
    {
        free(id_hex);
        free(msg_hex);
        return NULL;
    }

    cJSON_AddNumberToObject(root, "conn_type", conn_type);
    cJSON_AddStringToObject(root, "id", id_hex);
    cJSON_AddStringToObject(root, "msg", msg_hex);

    // 序列化为紧凑 JSON 字符串（内部 malloc，由调用方负责 free）
    char *json = cJSON_PrintUnformatted(root);

    // 释放中间对象和临时十六进制字符串
    cJSON_Delete(root);
    free(id_hex);
    free(msg_hex);
    return json;
}

int msg_codec_json_to_bin(const char *json, char *out_bin, int buf_len)
{
    if (!json || !out_bin || buf_len < 3)
    {
        return -1;
    }

    cJSON *root = cJSON_Parse(json);
    if (!root)
    {
        log_error("JSON 解析失败");
        return -1;
    }

    cJSON *conn_item = cJSON_GetObjectItem(root, "conn_type");
    cJSON *id_item = cJSON_GetObjectItem(root, "id");
    cJSON *msg_item = cJSON_GetObjectItem(root, "msg");

    // 严格校验字段存在性与数据类型，防止后续访问空指针崩溃
    if (!cJSON_IsNumber(conn_item) || !cJSON_IsString(id_item) || !cJSON_IsString(msg_item))
    {
        log_error("JSON 缺少必要字段或类型错误 (需要 conn_type/id/msg)");
        cJSON_Delete(root);
        return -1;
    }

    int id_len = 0;
    int msg_len = 0;
    char *id = utils_hex_to_bytes(id_item->valuestring, &id_len);
    char *msg = utils_hex_to_bytes(msg_item->valuestring, &msg_len);
    // 长度字段各占 1 字节，因此 id_len 和 msg_len 上限均为 255
    if (!id || !msg || id_len <= 0 || msg_len <= 0 || id_len > 255 || msg_len > 255)
    {
        log_error("id 或 msg 的十六进制字段解析失败");
        free(id);
        free(msg);
        cJSON_Delete(root);
        return -1;
    }

    // 校验输出缓冲区容量，防止 memcpy 越界
    int total_len = 3 + id_len + msg_len;
    if (buf_len < total_len)
    {
        log_error("输出缓存不足: need=%d, cap=%d", total_len, buf_len);
        free(id);
        free(msg);
        cJSON_Delete(root);
        return -1;
    }

    // 按 [conn_type][id_len][msg_len][id][msg] 拼装内部二进制帧
    out_bin[0] = (char)conn_item->valueint;
    out_bin[1] = (char)id_len;
    out_bin[2] = (char)msg_len;
    memcpy(out_bin + 3, id, (size_t)id_len);
    memcpy(out_bin + 3 + id_len, msg, (size_t)msg_len);

    free(id);
    free(msg);
    cJSON_Delete(root);
    return total_len;
}