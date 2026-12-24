#ifndef __MQTT_CLIENT_H
#define __MQTT_CLIENT_H

/**
 * @brief MQTT 下行消息接收回调函数类型
 * @param json 以 '\0' 结尾的 JSON 字符串（由框架负责释放，回调内无需 free）
 * @return 返回 0 表示处理成功，非 0 表示处理失败
 */
typedef int (*MqttRecvCb_t)(const char *json);

/**
 * @brief 创建并连接 MQTT Broker，同时订阅下行主题
 * @return 成功返回 0，失败返回 -1
 */
int mqtt_client_init(void);

/**
 * @brief 断开 MQTT 连接并释放客户端资源
 */
void mqtt_client_close(void);

/**
 * @brief 向云端上行主题发布一条 JSON 消息（多线程并发发布安全；调用 mqtt_client_close 前需先停掉发布线程）
 * @param json 待发布的 JSON 字符串
 * @return 成功返回 0，失败返回 -1
 */
int mqtt_client_publish(const char *json);

/**
 * @brief 注册下行消息处理回调函数
 * @param callback 回调函数指针
 */
void mqtt_client_set_recv_cb(MqttRecvCb_t callback);

#endif