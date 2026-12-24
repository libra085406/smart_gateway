#ifndef __MSG_CODEC_H
#define __MSG_CODEC_H

/**
 * @brief 网关内部二进制帧转 JSON 字符串（调用方需 free 返回值）
 *        二进制格式: [conn_type(1B)][id_len(1B)][msg_len(1B)][id][msg]
 * @param bin     内部二进制数据
 * @param bin_len 二进制数据长度
 * @return 成功返回堆分配的 JSON 字符串，失败返回 NULL
 */
char *msg_codec_bin_to_json(const char *bin, int bin_len);

/**
 * @brief JSON 字符串转网关内部二进制帧
 * @param json    输入 JSON 字符串（需含数值型 conn_type，以及解码后 1~255 字节的十六进制字符串 id、msg）
 * @param out_bin 调用方提供的输出缓冲区
 * @param buf_len 输出缓冲区容量（字节）
 * @return 成功返回实际写入字节数，失败返回 -1
 */
int msg_codec_json_to_bin(const char *json, char *out_bin, int buf_len);

#endif