#ifndef __MQTT_CLIENT_H
#define __MQTT_CLIENT_H

typedef int (*MqttRecvCb_t)(const char *json);

int mqtt_client_init(void);
void mqtt_client_close(void);
int mqtt_client_publish(const char *json);
void mqtt_client_set_recv_cb(MqttRecvCb_t callback);

#endif