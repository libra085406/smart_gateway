#include "http_client.h"
#include "../../thirdparty/log/log.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// 限制单次 JSON 响应最大体积，防止异常大包耗尽嵌入式设备内存
#define HTTP_MAX_JSON_BYTES (64 * 1024)

/**
 * @brief 动态内存缓冲结构（用于拼接收到的分段 HTTP 响应数据）
 */
typedef struct
{
    char *data; // 堆内存首地址
    size_t len; // 当前已写入的有效字节数
    size_t cap; // 当前已分配的总容量
} HttpMemBuf_t;

/**
 * @brief libcurl 写回调函数：HTTP 响应可能分多次到达，此处按倍增策略动态扩容并追加
 */
static size_t write_mem_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    size_t chunk_len = size * nmemb;
    HttpMemBuf_t *buf = (HttpMemBuf_t *)userdata;

    // 预留 1 字节存放字符串结束符 '\0'
    if (buf->len + chunk_len + 1 > HTTP_MAX_JSON_BYTES)
    {
        log_error("HTTP JSON 响应超过上限 (%d 字节)", HTTP_MAX_JSON_BYTES);
        return 0; // libcurl 规定：返回值与 chunk_len 不等时会立刻报错中止传输
    }

    // 容量不足时按 2 倍扩容，减少频繁 realloc 开销
    if (buf->len + chunk_len + 1 > buf->cap)
    {
        size_t new_cap = buf->cap ? buf->cap * 2 : 1024;
        while (new_cap < buf->len + chunk_len + 1)
        {
            new_cap *= 2;
        }
        char *new_data = (char *)realloc(buf->data, new_cap);
        if (!new_data)
        {
            return 0; // 扩容失败时原 buf->data 仍有效，由外层统一 free
        }
        buf->data = new_data;
        buf->cap = new_cap;
    }

    memcpy(buf->data + buf->len, ptr, chunk_len);
    buf->len += chunk_len;
    buf->data[buf->len] = '\0';
    return chunk_len;
}

char *http_client_get_json(const char *url)
{
    if (!url)
    {
        return NULL;
    }

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        log_error("curl_easy_init 失败");
        return NULL;
    }

    // 预分配初始 1KB 接收缓冲
    HttpMemBuf_t mem = {0};
    mem.data = (char *)malloc(1024);
    if (!mem.data)
    {
        curl_easy_cleanup(curl);
        return NULL;
    }
    mem.cap = 1024;
    mem.data[0] = '\0';

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_mem_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &mem);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L); // 允许自动跟随 3xx 重定向（如 301/302/307/308）
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);    // HTTP 4xx/5xx（如 503 熔断）直接判失败
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L); // 建连超时 5 秒，防弱网死等
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);       // 总请求超时 15 秒

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK)
    {
        log_error("GET %s 失败 (HTTP=%ld, curl=%s)", url, http_code, curl_easy_strerror(res));
        free(mem.data);
        return NULL;
    }

    return mem.data;
}

int http_client_download(const char *url, const char *save_path)
{
    if (!url || !save_path)
    {
        return -1;
    }

    // 以二进制写模式创建本地文件（Linux 下与 "w" 等效，保留 b 兼容跨平台习惯）
    FILE *fp = fopen(save_path, "wb");
    if (!fp)
    {
        log_error("无法创建本地文件: %s", save_path);
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        log_error("curl_easy_init 失败");
        fclose(fp);
        unlink(save_path);
        return -1;
    }

    // 直接复用标准库 fwrite 作为写回调，将响应流边收边落盘，无需整包缓存在内存
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, fwrite);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L); // 固件下载放宽至 120 秒超时

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    fclose(fp);

    // 校验传输结果与 HTTP 200 状态码，失败时删除半截残留文件
    if (res != CURLE_OK || http_code != 200)
    {
        log_error("下载 %s 失败 (HTTP=%ld, curl=%s)", url, http_code, curl_easy_strerror(res));
        unlink(save_path);
        return -1;
    }

    return 0;
}