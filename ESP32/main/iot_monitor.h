#ifndef IOT_MONITOR_H
#define IOT_MONITOR_H

#include <stdbool.h>
#include <stdint.h>
#include "config_store.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t seq;
    float    t_motor_c;
    float    t_amb_c;
    float    humidity;
    uint16_t vib_hz;
    uint8_t  motor_running;
    uint8_t  uno_state;
    uint8_t  issued_cmd;
    float    ai_score;
    uint16_t fault_mask;
    uint32_t inf_latency_us;
    uint32_t crc_errors;
} iot_telemetry_event_t;

typedef struct {
    bool     enabled;
    bool     wifi_connected;
    bool     mqtt_connected;
    uint32_t published_count;
    uint32_t dropped_count;
} iot_monitor_stats_t;

void iot_monitor_start(const edgeai_runtime_cfg_t *cfg);
void iot_monitor_publish(const iot_telemetry_event_t *ev);
void iot_monitor_get_stats(iot_monitor_stats_t *out);

#ifdef __cplusplus
}
#endif

#endif /* IOT_MONITOR_H */
