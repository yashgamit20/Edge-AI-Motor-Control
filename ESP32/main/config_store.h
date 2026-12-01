#ifndef CONFIG_STORE_H
#define CONFIG_STORE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float   ai_slow_thresh;
    float   ai_stop_thresh;
    uint8_t hyst_escalate;
    uint8_t hyst_recover;
    bool    mqtt_enabled;
    char    wifi_ssid[33];
    char    wifi_pass[65];
    char    mqtt_uri[128];
    char    mqtt_topic[64];
} edgeai_runtime_cfg_t;

void config_store_load_defaults(edgeai_runtime_cfg_t *cfg);
void config_store_init_and_load(edgeai_runtime_cfg_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* CONFIG_STORE_H */
