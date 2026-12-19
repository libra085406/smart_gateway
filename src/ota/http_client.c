#include "http_client.h"
#include "log/log.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HTTP_MAX_JSON_BYTES (64 * 1024)

typedef struct
{
    char *data;
    size_t len;
    size_t cap;
} HttpMemBuf_t;

static size_t write_mem_cb(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    size_t chunk_len = size * nmemb;
    HttpMemBuf_t *buf = (HttpMemBuf_t *)userdata;

    if (buf->len + chunk_len + 1 > HTTP_MAX_JSON_BYTES)
    {
        log_error("HTTP JSON 响应超过上限 (%d 字节)", HTTP_MAX_JSON_BYTES);
        return 0; // 返回值与 chunk_len 不等将触发 curl 报错中止
    }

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
            return 0;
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
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);   // HTTP 4xx/5xx（如 503 熔断）直接判失败
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);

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

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, fwrite);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    fclose(fp);

    if (res != CURLE_OK || http_code != 200)
    {
        log_error("下载 %s 失败 (HTTP=%ld, curl=%s)", url, http_code, curl_easy_strerror(res));
        unlink(save_path);
        return -1;
    }

    return 0;
}