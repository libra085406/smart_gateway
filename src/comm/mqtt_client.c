#include "mqtt_client.h"
#include "MQTTClient.h"
#include "config.h"
#include "log/log.h"
#include <stdlib.h>
#include <string.h>

#ifndef GW_MQTT_QOS
#define GW_MQTT_QOS 1
#endif

#ifndef GW_MQTT_TIMEOUT_MS
#define GW_MQTT_TIMEOUT_MS 10000L
#endif

static MQTTClient client = NULL;
static int is_initialized = 0;
static MqttRecvCb_t recv_callback = NULL;

static void on_delivered(void *context, MQTTClient_deliveryToken dt)
{
    (void)context;
    (void)dt;
    log_debug("MQTT 消息发送确认完成");
}

static int on_msg_arrived(void *context, char *topic_name, int topic_len, MQTTClient_message *message)
{
    (void)context;
    (void)topic_len;

    int accepted = 1;
    if (recv_callback && message && message->payload && message->payloadlen > 0)
    {
        // Paho 的 payload 不保证带 '\0'，必须拷贝并手动补齐字符串结束符
        char *json_buf = (char *)malloc((size_t)message->payloadlen + 1);
        if (json_buf)
        {
            memcpy(json_buf, message->payload, (size_t)message->payloadlen);
            json_buf[message->payloadlen] = '\0';
            accepted = (recv_callback(json_buf) == 0) ? 1 : 0;
            free(json_buf);
        }
        else
        {
            accepted = 0;
        }
    }

    MQTTClient_freeMessage(&message);
    MQTTClient_free(topic_name);
    return accepted;
}

static void on_conn_lost(void *context, char *cause)
{
    (void)context;
    log_error("MQTT 连接断开，原因: %s", cause ? cause : "unknown");
}

int mqtt_client_init(void)
{
    MQTTClient_connectOptions conn_opts = MQTTClient_connectOptions_initializer;
    conn_opts.keepAliveInterval = 20;
    conn_opts.cleansession = 1;

    if (MQTTClient_create(&client, GW_MQTT_ADDRESS, GW_MQTT_CLIENT_ID,
                          MQTTCLIENT_PERSISTENCE_NONE, NULL) != MQTTCLIENT_SUCCESS)
    {
        log_error("MQTT 客户端创建失败: %s", GW_MQTT_ADDRESS);
        return -1;
    }

    if (MQTTClient_setCallbacks(client, NULL, on_conn_lost, on_msg_arrived, on_delivered) != MQTTCLIENT_SUCCESS)
    {
        log_error("MQTT 回调注册失败");
        MQTTClient_destroy(&client);
        return -1;
    }

    if (MQTTClient_connect(client, &conn_opts) != MQTTCLIENT_SUCCESS)
    {
        log_error("MQTT 服务器连接失败: %s", GW_MQTT_ADDRESS);
        MQTTClient_destroy(&client);
        return -1;
    }

    if (MQTTClient_subscribe(client, GW_MQTT_TOPIC_R2G, GW_MQTT_QOS) != MQTTCLIENT_SUCCESS)
    {
        log_error("MQTT 订阅主题失败: %s", GW_MQTT_TOPIC_R2G);
        MQTTClient_disconnect(client, GW_MQTT_TIMEOUT_MS);
        MQTTClient_destroy(&client);
        return -1;
    }

    is_initialized = 1;
    log_info("MQTT 连接并订阅成功 (%s -> %s)", GW_MQTT_ADDRESS, GW_MQTT_TOPIC_R2G);
    return 0;
}

void mqtt_client_close(void)
{
    if (!is_initialized)
    {
        return;
    }
    MQTTClient_disconnect(client, GW_MQTT_TIMEOUT_MS);
    MQTTClient_destroy(&client);
    client = NULL;
    is_initialized = 0;
}

int mqtt_client_publish(const char *json)
{
    if (!is_initialized || !json)
    {
        return -1;
    }

    // 使用局部变量避免多线程并发发布产生竞争
    MQTTClient_message pubmsg = MQTTClient_message_initializer;
    pubmsg.payload = (void *)json;
    pubmsg.payloadlen = (int)strlen(json);
    pubmsg.qos = GW_MQTT_QOS;
    pubmsg.retained = 0;

    if (MQTTClient_publishMessage(client, GW_MQTT_TOPIC_G2R, &pubmsg, NULL) != MQTTCLIENT_SUCCESS)
    {
        log_error("MQTT 消息发布失败");
        return -1;
    }

    log_debug("MQTT 发布成功: %s", json);
    return 0;
}

void mqtt_client_set_recv_cb(MqttRecvCb_t callback)
{
    recv_callback = callback;
}