// The part of esp-mqtt that ha.cpp uses; the broker is in ha_test.cpp.
#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef const char *esp_event_base_t;
typedef void (*esp_event_handler_t)(void *arg, esp_event_base_t base, int32_t id, void *data);
struct FakeClient;
typedef FakeClient *esp_mqtt_client_handle_t;
typedef enum { MQTT_EVENT_ANY = -1, MQTT_EVENT_ERROR, MQTT_EVENT_CONNECTED, MQTT_EVENT_DISCONNECTED, MQTT_EVENT_DATA } esp_mqtt_event_id_t;
enum { MQTT_TRANSPORT_OVER_TCP = 1 };
enum { MQTT_ERROR_TYPE_TCP_TRANSPORT = 1, MQTT_ERROR_TYPE_CONNECTION_REFUSED };
enum { MQTT_CONNECTION_REFUSE_BAD_USERNAME = 4, MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED };
typedef struct { int error_type, connect_return_code; } esp_mqtt_error_codes_t;
typedef struct {
    const char *topic, *data;
    int topic_len, data_len;
    esp_mqtt_error_codes_t *error_handle;
} esp_mqtt_event_t;
typedef esp_mqtt_event_t *esp_mqtt_event_handle_t;
typedef struct {
    struct { struct { const char *hostname; uint32_t port; int transport; } address; } broker;
    struct { const char *client_id, *username; struct { const char *password; } authentication; } credentials;
    struct { struct { const char *topic, *msg; int msg_len, qos, retain; } last_will; int keepalive; } session;
    struct { int reconnect_timeout_ms, timeout_ms; } network;
    struct { int size, out_size; } buffer;
    struct { int stack_size, priority; } task;
} esp_mqtt_client_config_t;
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *config);
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t c, esp_mqtt_event_id_t id, esp_event_handler_t fn, void *arg);
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c);
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t c);
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t c);
int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char *topic, int qos);
int esp_mqtt_client_publish(esp_mqtt_client_handle_t c, const char *topic, const char *data, int len, int qos, int retain);
