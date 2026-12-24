#ifndef __HTTP_CLIENT_H
#define __HTTP_CLIENT_H

/**
 * @brief 发送 HTTP GET 请求获取文本/JSON 响应（调用方需 free 返回值）
 * @param url 请求地址
 * @return 成功返回堆分配的响应字符串，失败、HTTP >= 400 或响应达 64KB 上限时返回 NULL
 */
char *http_client_get_json(const char *url);

/**
 * @brief 流式下载远程文件到本地路径（仅接受 HTTP 200，不支持断点续传；失败自动清理残留文件）
 * @param url       下载地址
 * @param save_path 本地保存路径
 * @return 0 成功，-1 失败
 */
int http_client_download(const char *url, const char *save_path);

#endif