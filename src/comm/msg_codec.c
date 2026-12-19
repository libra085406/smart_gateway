#include "msg_codec.h"
#include "cJSON/cJSON.h"
#include "log/log.h"
#include "utils.h"
#include <stdlib.h>
#include <string.h>

char *msg_codec_bin_to_json(const char *bin, int bin_len)
{
    if (!bin || bin_len < 3)
    {
        log_error("二进制消息参数非法或长度不足: %d", bin_len);
        return NULL;
    }

    int conn_type = (unsigned char)bin[0];
    int id_len = (unsigned char)bin[1];
    int msg_len = (unsigned char)bin[2];

    if (id_len <= 0 || msg_len <= 0 || bin_len < 3 + id_len + msg_len)
    {
        log_error("二进制消息长度校验失败: total=%d, id=%d, msg=%d", bin_len, id_len, msg_len);
        return NULL;
    }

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

    char *json = cJSON_PrintUnformatted(root);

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
    if (!id || !msg || id_len <= 0 || msg_len <= 0 || id_len > 255 || msg_len > 255)
    {
        log_error("id 或 msg 的十六进制字段解析失败");
        free(id);
        free(msg);
        cJSON_Delete(root);
        return -1;
    }

    int total_len = 3 + id_len + msg_len;
    if (buf_len < total_len)
    {
        log_error("输出缓存不足: need=%d, cap=%d", total_len, buf_len);
        free(id);
        free(msg);
        cJSON_Delete(root);
        return -1;
    }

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