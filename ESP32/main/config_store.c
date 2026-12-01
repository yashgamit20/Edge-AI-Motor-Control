#include "config_store.h"

#include <string.h>
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = "CFG";
static const char *NVS_NS = "edgeai_cfg";

void config_store_load_defaults(edgeai_runtime_cfg_t *cfg) {
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->ai_slow_thresh = 0.50f;
    cfg->ai_stop_thresh = 0.85f;
    cfg->hyst_escalate  = 2U;
    cfg->hyst_recover   = 5U;

#ifdef CONFIG_EDGEAI_MQTT_ENABLE
    cfg->mqtt_enabled = true;
    snprintf(cfg->wifi_ssid, sizeof(cfg->wifi_ssid), "%s", CONFIG_EDGEAI_WIFI_SSID);
    snprintf(cfg->wifi_pass, sizeof(cfg->wifi_pass), "%s", CONFIG_EDGEAI_WIFI_PASSWORD);
    snprintf(cfg->mqtt_uri, sizeof(cfg->mqtt_uri), "%s", CONFIG_EDGEAI_MQTT_BROKER_URI);
    snprintf(cfg->mqtt_topic, sizeof(cfg->mqtt_topic), "%s", CONFIG_EDGEAI_MQTT_TOPIC);
#else
    cfg->mqtt_enabled = false;
    snprintf(cfg->mqtt_topic, sizeof(cfg->mqtt_topic), "edgeai/motor01/telemetry");
#endif
}

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void config_store_init_and_load(edgeai_runtime_cfg_t *cfg) {
    if (cfg == NULL) {
        return;
    }
    config_store_load_defaults(cfg);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing NVS partition for re-init");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NVS init failed (%s); using compile-time defaults", esp_err_to_name(err));
        return;
    }

    nvs_handle_t h;
    err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "No NVS overrides (%s); using defaults", esp_err_to_name(err));
        return;
    }

    uint32_t val = 0;
    if (nvs_get_u32(h, "slow_x1000", &val) == ESP_OK) {
        cfg->ai_slow_thresh = (float)clamp_u32(val, 100U, 950U) / 1000.0f;
    }
    if (nvs_get_u32(h, "stop_x1000", &val) == ESP_OK) {
        cfg->ai_stop_thresh = (float)clamp_u32(val, 200U, 990U) / 1000.0f;
    }
    if (cfg->ai_stop_thresh <= cfg->ai_slow_thresh) {
        cfg->ai_stop_thresh = cfg->ai_slow_thresh + 0.15f;
        if (cfg->ai_stop_thresh > 0.99f) {
            cfg->ai_stop_thresh = 0.99f;
        }
    }

    uint8_t u8 = 0;
    if (nvs_get_u8(h, "hyst_esc", &u8) == ESP_OK && u8 >= 1U && u8 <= 20U) {
        cfg->hyst_escalate = u8;
    }
    if (nvs_get_u8(h, "hyst_rec", &u8) == ESP_OK && u8 >= 1U && u8 <= 50U) {
        cfg->hyst_recover = u8;
    }
    if (nvs_get_u8(h, "mqtt_en", &u8) == ESP_OK) {
        cfg->mqtt_enabled = (u8 != 0U);
    }

    size_t len = sizeof(cfg->wifi_ssid);
    (void)nvs_get_str(h, "wifi_ssid", cfg->wifi_ssid, &len);
    len = sizeof(cfg->wifi_pass);
    (void)nvs_get_str(h, "wifi_pass", cfg->wifi_pass, &len);
    len = sizeof(cfg->mqtt_uri);
    (void)nvs_get_str(h, "mqtt_uri", cfg->mqtt_uri, &len);
    len = sizeof(cfg->mqtt_topic);
    (void)nvs_get_str(h, "mqtt_topic", cfg->mqtt_topic, &len);

    nvs_close(h);
    ESP_LOGI(TAG, "Loaded NVS config: slow=%.2f stop=%.2f esc=%u rec=%u mqtt=%d",
             cfg->ai_slow_thresh, cfg->ai_stop_thresh,
             (unsigned)cfg->hyst_escalate, (unsigned)cfg->hyst_recover,
             cfg->mqtt_enabled ? 1 : 0);
}
