#include "iot_monitor.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>

#include "edgeai_protocol.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "IOT";

static QueueHandle_t        s_pub_queue = NULL;
static edgeai_runtime_cfg_t s_cfg;
static volatile bool        s_wifi_up   = false;
static volatile bool        s_mqtt_up   = false;
static volatile uint32_t    s_pub_ok    = 0U;
static volatile uint32_t    s_pub_drop  = 0U;

static void wifi_event_handler(
    void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_up = false;
        s_mqtt_up = false;
        ESP_LOGW(TAG, "Wi-Fi disconnected; scheduling reconnect");
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_wifi_up = true;
        ESP_LOGI(TAG, "Wi-Fi got IP; MQTT publisher ready");
    }
}

/* Parse "mqtt://host:port" or "host:port" */
static bool parse_broker_uri(const char *uri, char *host, size_t host_cap, char *port, size_t port_cap) {
    if (uri == NULL || uri[0] == '\0') {
        return false;
    }
    const char *p = uri;
    const char *scheme = strstr(uri, "://");
    if (scheme != NULL) {
        p = scheme + 3;
    }
    const char *colon = strchr(p, ':');
    const char *slash = strchr(p, '/');
    size_t hlen = colon ? (size_t)(colon - p) : (slash ? (size_t)(slash - p) : strlen(p));
    if (hlen == 0U || hlen >= host_cap) {
        return false;
    }
    memcpy(host, p, hlen);
    host[hlen] = '\0';

    if (colon != NULL) {
        size_t plen = slash ? (size_t)(slash - (colon + 1)) : strlen(colon + 1);
        if (plen == 0U || plen >= port_cap) {
            return false;
        }
        memcpy(port, colon + 1, plen);
        port[plen] = '\0';
    } else {
        snprintf(port, port_cap, "1883");
    }
    return true;
}

static size_t mqtt_encode_rem_len(uint8_t *dst, size_t rem_len) {
    size_t idx = 0U;
    do {
        uint8_t byte = (uint8_t)(rem_len % 128U);
        rem_len /= 128U;
        if (rem_len > 0U) {
            byte |= 0x80U;
        }
        dst[idx++] = byte;
    } while (rem_len > 0U && idx < 4U);
    return idx;
}

static int mqtt_connect_socket(const char *uri) {
    char host[64];
    char port[8];
    if (!parse_broker_uri(uri, host, sizeof(host), port, sizeof(port))) {
        return -1;
    }

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port, &hints, &res) != 0 || res == NULL) {
        return -1;
    }

    int sock = socket(res->ai_family, res->ai_socktype, 0);
    if (sock < 0) {
        freeaddrinfo(res);
        return -1;
    }

    struct timeval tv = {.tv_sec = 2, .tv_usec = 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (connect(sock, res->ai_addr, res->ai_addrlen) != 0) {
        close(sock);
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);

    /* MQTT 3.1.1 CONNECT packet (ClientID="edgeai-esp32", CleanSession=1, KeepAlive=30s) */
    static const uint8_t conn_pkt[] = {
        0x10, 24,
        0x00, 0x04, 'M', 'Q', 'T', 'T',
        0x04,       /* Protocol level 4 (3.1.1) */
        0x02,       /* Clean session */
        0x00, 0x1E, /* Keepalive 30s */
        0x00, 12, 'e', 'd', 'g', 'e', 'a', 'i', '-', 'e', 's', 'p', '3', '2'
    };
    if (send(sock, conn_pkt, sizeof(conn_pkt), 0) != (ssize_t)sizeof(conn_pkt)) {
        close(sock);
        return -1;
    }
    uint8_t connack[4] = {0};
    if (recv(sock, connack, sizeof(connack), 0) != 4 || connack[0] != 0x20 || connack[3] != 0x00) {
        close(sock);
        return -1;
    }
    return sock;
}

static bool mqtt_publish_qos0(int sock, const char *topic, const char *payload, size_t plen) {
    size_t tlen = strlen(topic);
    size_t rem_len = 2U + tlen + plen;
    uint8_t hdr[8];
    hdr[0] = 0x30; /* PUBLISH QoS 0 */
    size_t rbytes = mqtt_encode_rem_len(&hdr[1], rem_len);

    uint8_t tlen_be[2] = {(uint8_t)(tlen >> 8), (uint8_t)(tlen & 0xFFU)};
    if (send(sock, hdr, 1U + rbytes, 0) < 0) return false;
    if (send(sock, tlen_be, 2U, 0) < 0)      return false;
    if (send(sock, topic, tlen, 0) < 0)      return false;
    if (send(sock, payload, plen, 0) < 0)    return false;
    return true;
}

static void iot_publish_task(void *arg) {
    (void)arg;
    iot_telemetry_event_t ev;
    char                  json[320];
    int                   sock = -1;
    TickType_t            last_retry = 0;

    while (1) {
        if (xQueueReceive(s_pub_queue, &ev, pdMS_TO_TICKS(5000)) != pdTRUE) {
            if (sock >= 0) {
                static const uint8_t pingreq[2] = {0xC0, 0x00};
                if (send(sock, pingreq, sizeof(pingreq), 0) != 2) {
                    close(sock);
                    sock = -1;
                    s_mqtt_up = false;
                }
            }
            continue;
        }

        if (!s_wifi_up) {
            if (sock >= 0) {
                close(sock);
                sock = -1;
            }
            s_mqtt_up = false;
            s_pub_drop++;
            continue;
        }

        if (sock < 0) {
            TickType_t now = xTaskGetTickCount();
            if ((now - last_retry) >= pdMS_TO_TICKS(5000)) {
                last_retry = now;
                sock = mqtt_connect_socket(s_cfg.mqtt_uri);
                s_mqtt_up = (sock >= 0);
            }
        }

        if (sock < 0) {
            s_pub_drop++;
            continue;
        }

        int len = snprintf(
            json, sizeof(json),
            "{\"seq\":%u,\"t_motor\":%.2f,\"t_amb\":%.2f,\"hum\":%.2f,"
            "\"vib_hz\":%u,\"motor\":%u,\"uno_state\":\"%s\",\"cmd\":\"%s\","
            "\"ai_score\":%.3f,\"faults\":%u,\"inf_us\":%lu,\"crc_err\":%lu}",
            (unsigned)ev.seq,
            ev.t_motor_c,
            ev.t_amb_c,
            ev.humidity,
            (unsigned)ev.vib_hz,
            (unsigned)ev.motor_running,
            edgeai_state_name((edgeai_state_t)ev.uno_state),
            edgeai_cmd_name((edgeai_cmd_t)ev.issued_cmd),
            ev.ai_score,
            (unsigned)ev.fault_mask,
            (unsigned long)ev.inf_latency_us,
            (unsigned long)ev.crc_errors);

        if (len > 0 && len < (int)sizeof(json)) {
            if (mqtt_publish_qos0(sock, s_cfg.mqtt_topic, json, (size_t)len)) {
                s_pub_ok++;
            } else {
                close(sock);
                sock = -1;
                s_mqtt_up = false;
                s_pub_drop++;
            }
        }
    }
}

void iot_monitor_start(const edgeai_runtime_cfg_t *cfg) {
    if (cfg == NULL) {
        return;
    }
    s_cfg = *cfg;

    if (!s_cfg.mqtt_enabled || s_cfg.wifi_ssid[0] == '\0' || s_cfg.mqtt_uri[0] == '\0') {
        ESP_LOGI(TAG, "MQTT telemetry disabled (local UART safety & Edge-AI active)");
        s_cfg.mqtt_enabled = false;
        return;
    }

    s_pub_queue = xQueueCreate(8, sizeof(iot_telemetry_event_t));
    if (s_pub_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create MQTT publish queue");
        s_cfg.mqtt_enabled = false;
        return;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    (void)esp_netif_create_default_wifi_sta();

    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wcfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t sta_cfg;
    memset(&sta_cfg, 0, sizeof(sta_cfg));
    size_t ssid_len = strnlen(s_cfg.wifi_ssid, sizeof(sta_cfg.sta.ssid));
    size_t pass_len = strnlen(s_cfg.wifi_pass, sizeof(sta_cfg.sta.password));
    memcpy(sta_cfg.sta.ssid, s_cfg.wifi_ssid, ssid_len);
    memcpy(sta_cfg.sta.password, s_cfg.wifi_pass, pass_len);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    xTaskCreate(iot_publish_task, "iot_pub", 4096, NULL, 2, NULL);
    ESP_LOGI(TAG, "Wi-Fi/MQTT 3.1.1 monitor initialized (non-blocking lwIP)");
}

void iot_monitor_publish(const iot_telemetry_event_t *ev) {
    if (!s_cfg.mqtt_enabled || s_pub_queue == NULL || ev == NULL) {
        return;
    }
    if (xQueueSend(s_pub_queue, ev, 0) != pdTRUE) {
        s_pub_drop++;
    }
}

void iot_monitor_get_stats(iot_monitor_stats_t *out) {
    if (out == NULL) {
        return;
    }
    out->enabled         = s_cfg.mqtt_enabled;
    out->wifi_connected  = s_wifi_up;
    out->mqtt_connected  = s_mqtt_up;
    out->published_count = s_pub_ok;
    out->dropped_count   = s_pub_drop;
}
