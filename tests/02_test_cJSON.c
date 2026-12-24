#include "../thirdparty/log/log.h"
#include "../thirdparty/cJSON/cJSON.h"
#include <stdlib.h>

int main(void)
{
    int ret = -1;
    cJSON *root = NULL;
    cJSON *parsed = NULL;
    char *json_str = NULL;

    /* 1. 创建 JSON 对象 */
    root = cJSON_CreateObject();
    if (root == NULL) {
        log_error("cJSON_CreateObject failed");
        goto cleanup;
    }

    if (cJSON_AddStringToObject(root, "name", "zhangsan") == NULL ||
        cJSON_AddNumberToObject(root, "age", 18) == NULL) {
        log_error("Failed to add fields to JSON object");
        goto cleanup;
    }

    json_str = cJSON_PrintUnformatted(root);
    if (json_str == NULL) {
        log_error("cJSON_PrintUnformatted failed");
        goto cleanup;
    }
    log_info("json: %s", json_str);

    /* 2. 解析 JSON 字符串 */
    parsed = cJSON_Parse(json_str);
    if (parsed == NULL) {
        const char *err = cJSON_GetErrorPtr();
        log_error("cJSON_Parse failed before: %s", err ? err : "unknown");
        goto cleanup;
    }

    const cJSON *name_item = cJSON_GetObjectItemCaseSensitive(parsed, "name");
    const cJSON *age_item  = cJSON_GetObjectItemCaseSensitive(parsed, "age");

    if (!cJSON_IsString(name_item) || name_item->valuestring == NULL ||
        !cJSON_IsNumber(age_item)) {
        log_error("Invalid JSON field types");
        goto cleanup;
    }

    log_info("name: %s, age: %d", name_item->valuestring, age_item->valueint);
    ret = 0;

cleanup:
    cJSON_free(json_str); /* 等价于 free，且兼容自定义内存分配器；传 NULL 安全 */
    cJSON_Delete(parsed); /* cJSON_Delete 内部会判空，传 NULL 安全 */
    cJSON_Delete(root);
    return ret;
}