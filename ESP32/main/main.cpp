#include <atomic>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "config_store.h"
#include "edgeai_config.h"
#include "edgeai_protocol.h"
#include "features.h"
#include "iot_monitor.h"
#include "model.h"

#define UART_PORT       UART_NUM_2
#define UART_TX_PIN     17
#define UART_RX_PIN     16
#define UART_RX_BUF_SZ  2048

static const char *TAG = "EDGEAI_ESP32";

typedef struct {
    edgeai_telemetry_t tel;
    double             rx_time_s;
} rx_telemetry_msg_t;

typedef struct {
    uint8_t  cmd;
    uint16_t score_x1000;
    uint16_t fault_mask;
} tx_cmd_msg_t;

static edgeai_runtime_cfg_t g_cfg;
static QueueHandle_t        g_tel_queue = NULL;
static QueueHandle_t        g_cmd_queue = NULL;

static TaskHandle_t         g_rx_task_handle   = NULL;
static TaskHandle_t         g_inf_task_handle  = NULL;
static TaskHandle_t         g_tx_task_handle   = NULL;
static TaskHandle_t         g_diag_task_handle = NULL;

/* Diagnostic counters (thread-safe atomics across FreeRTOS tasks) */
static std::atomic<uint32_t> g_rx_ok_cnt{0U};
static std::atomic<uint32_t> g_rx_parse_err{0U};
static std::atomic<uint32_t> g_rx_crc_err{0U};
static std::atomic<uint32_t> g_rx_q_drop{0U};
static std::atomic<uint32_t> g_tx_cmd_cnt{0U};
static std::atomic<uint32_t> g_inf_count{0U};
static std::atomic<uint32_t> g_last_inf_us{0U};
static std::atomic<uint32_t> g_max_inf_us{0U};
static std::atomic<uint64_t> g_sum_inf_us{0ULL};
static edgeai_line_rx_t     g_line_rx;
static edgeai_seq_tracker_t g_rx_seq;

/* --------------------------------------------------------------------------
 * Task 1: UART Reception, Framing, CRC-8, and Sequence Checking
 * -------------------------------------------------------------------------- */
static void uart_rx_task(void *arg) {
    (void)arg;
    esp_task_wdt_add(NULL);

    uint8_t chunk[128];
    char    line[EDGEAI_MAX_LINE_LEN];

    while (1) {
        esp_task_wdt_reset();
        int n = uart_read_bytes(UART_PORT, chunk, sizeof(chunk), pdMS_TO_TICKS(100));
        if (n <= 0) {
            continue;
        }

        for (int i = 0; i < n; i++) {
            if (!edgeai_line_rx_push(&g_line_rx, (char)chunk[i], line, sizeof(line))) {
                continue;
            }
            if (line[0] == '#') {
                continue;
            }

            edgeai_telemetry_t tel;
            edgeai_parse_status_t st = edgeai_parse_telemetry(line, &tel);
            if (st != EDGEAI_PARSE_OK) {
                g_rx_parse_err.fetch_add(1U, std::memory_order_relaxed);
                if (st == EDGEAI_PARSE_ERR_CRC_MISMATCH) {
                    g_rx_crc_err.fetch_add(1U, std::memory_order_relaxed);
                }
                ESP_LOGW(TAG, "RX parse err=%s", edgeai_parse_status_name(st));
                continue;
            }

            edgeai_seq_status_t seq_st = edgeai_seq_check(&g_rx_seq, tel.seq);
            if (seq_st == EDGEAI_SEQ_DUPLICATE) {
                continue;
            }

            g_rx_ok_cnt.fetch_add(1U, std::memory_order_relaxed);
            rx_telemetry_msg_t msg;
            msg.tel       = tel;
            msg.rx_time_s = (double)esp_timer_get_time() / 1e6;

            if (xQueueSend(g_tel_queue, &msg, 0) != pdTRUE) {
                g_rx_q_drop.fetch_add(1U, std::memory_order_relaxed);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Task 2: Feature Extraction, TinyML Inference, and Hysteresis Decision
 * -------------------------------------------------------------------------- */
static void inference_task(void *arg) {
    (void)arg;
    esp_task_wdt_add(NULL);

    features_ctx_t fctx;
    features_init(&fctx);

    uint8_t      ai_state     = EDGEAI_CMD_NORMAL;
    uint8_t      slow_hyst    = 0U;
    uint8_t      stop_hyst    = 0U;
    uint8_t      recover_hyst = 0U;
    rx_telemetry_msg_t msg;

    while (1) {
        esp_task_wdt_reset();
        if (xQueueReceive(g_tel_queue, &msg, pdMS_TO_TICKS(1000)) != pdTRUE) {
            continue;
        }

        const edgeai_telemetry_t *tel = &msg.tel;
        float t_motor_c = (float)tel->t_motor_x100 / 100.0f;
        float t_amb_c   = (float)tel->t_amb_x100 / 100.0f;
        float hum_pct   = (float)tel->hum_x100 / 100.0f;

        bool sensors_invalid =
            ((tel->fault_mask & (EDGEAI_FAULT_LM35_RANGE | EDGEAI_FAULT_DHT_INVALID)) != 0U) ||
            (tel->t_motor_x100 <= -3900L) || (tel->t_amb_x100 <= -3900L);

        if (sensors_invalid) {
            /* Keep feature baseline uncorrupted during UNO sensor fault/init */
            tx_cmd_msg_t hb = {EDGEAI_CMD_HEARTBEAT, 0U, EDGEAI_FAULT_NONE};
            (void)xQueueSend(g_cmd_queue, &hb, 0);
            continue;
        }

        features_t f;
        if (!features_update(
                &fctx,
                t_motor_c,
                t_amb_c,
                hum_pct,
                (unsigned int)tel->vib_hz,
                (int)tel->motor_running,
                msg.rx_time_s,
                &f)) {
            continue;
        }

        int64_t t0    = esp_timer_get_time();
        float   score = edgeai_model_predict_score(f.vec);
        uint32_t lat_us = (uint32_t)(esp_timer_get_time() - t0);

        g_inf_count.fetch_add(1U, std::memory_order_relaxed);
        g_last_inf_us.store(lat_us, std::memory_order_relaxed);
        g_sum_inf_us.fetch_add((uint64_t)lat_us, std::memory_order_relaxed);
        uint32_t cur_max = g_max_inf_us.load(std::memory_order_relaxed);
        if (lat_us > cur_max) {
            g_max_inf_us.store(lat_us, std::memory_order_relaxed);
        }

        /* Hysteresis state transitions for AI command output */
        if (score >= g_cfg.ai_stop_thresh) {
            stop_hyst++;
            slow_hyst++;
            recover_hyst = 0U;
            if (stop_hyst >= g_cfg.hyst_escalate) {
                ai_state = EDGEAI_CMD_STOP;
            } else if (slow_hyst >= g_cfg.hyst_escalate && ai_state == EDGEAI_CMD_NORMAL) {
                ai_state = EDGEAI_CMD_SLOW;
            }
        } else if (score >= g_cfg.ai_slow_thresh) {
            stop_hyst    = 0U;
            recover_hyst = 0U;
            slow_hyst++;
            if (ai_state == EDGEAI_CMD_NORMAL && slow_hyst >= g_cfg.hyst_escalate) {
                ai_state = EDGEAI_CMD_SLOW;
            }
        } else {
            stop_hyst = 0U;
            slow_hyst = 0U;
            if (ai_state != EDGEAI_CMD_NORMAL) {
                recover_hyst++;
                if (recover_hyst >= g_cfg.hyst_recover) {
                    recover_hyst = 0U;
                    ai_state = (ai_state == EDGEAI_CMD_STOP) ? EDGEAI_CMD_SLOW : EDGEAI_CMD_NORMAL;
                }
            }
        }

        uint16_t ai_faults = EDGEAI_FAULT_NONE;
        if (ai_state == EDGEAI_CMD_SLOW) {
            ai_faults |= EDGEAI_FAULT_AI_ANOMALY_WARN;
        } else if (ai_state == EDGEAI_CMD_STOP) {
            ai_faults |= EDGEAI_FAULT_AI_ANOMALY_CRIT;
        }
        if (g_rx_crc_err.load(std::memory_order_relaxed) > 0U) {
            ai_faults |= EDGEAI_FAULT_CRC_ERR;
        }

        uint16_t score_x1000 = (uint16_t)(score * 1000.0f + 0.5f);
        if (score_x1000 > 1000U) {
            score_x1000 = 1000U;
        }

        tx_cmd_msg_t out_cmd = {ai_state, score_x1000, ai_faults};
        (void)xQueueSend(g_cmd_queue, &out_cmd, 0);

        iot_telemetry_event_t ev;
        ev.seq            = tel->seq;
        ev.t_motor_c      = t_motor_c;
        ev.t_amb_c        = t_amb_c;
        ev.humidity       = hum_pct;
        ev.vib_hz         = tel->vib_hz;
        ev.motor_running  = tel->motor_running;
        ev.uno_state      = tel->safety_state;
        ev.issued_cmd     = ai_state;
        ev.ai_score       = score;
        ev.fault_mask     = (uint16_t)(tel->fault_mask | ai_faults);
        ev.inf_latency_us = lat_us;
        ev.crc_errors     = g_rx_crc_err.load(std::memory_order_relaxed);
        iot_monitor_publish(&ev);

        ESP_LOGI(
            TAG,
            "seq=%u T=%.1f Ta=%.1f dTdev=%.2f Vib=%u UNO=%s score=%.3f -> CMD=%s (%lu us)",
            (unsigned)tel->seq,
            t_motor_c,
            t_amb_c,
            f.dt_dev,
            (unsigned)tel->vib_hz,
            edgeai_state_name((edgeai_state_t)tel->safety_state),
            score,
            edgeai_cmd_name((edgeai_cmd_t)ai_state),
            (unsigned long)lat_us);
    }
}

/* --------------------------------------------------------------------------
 * Task 3: UART Command & Heartbeat Transmitter
 * -------------------------------------------------------------------------- */
static void control_tx_task(void *arg) {
    (void)arg;
    uint16_t     tx_seq = 0U;
    tx_cmd_msg_t msg;
    char         frame[EDGEAI_MAX_LINE_LEN];

    while (1) {
        if (xQueueReceive(g_cmd_queue, &msg, pdMS_TO_TICKS(EDGEAI_HEARTBEAT_PERIOD_MS)) != pdTRUE) {
            msg.cmd         = EDGEAI_CMD_HEARTBEAT;
            msg.score_x1000 = 0U;
            msg.fault_mask  = (g_rx_crc_err.load(std::memory_order_relaxed) > 0U)
                                  ? EDGEAI_FAULT_CRC_ERR
                                  : EDGEAI_FAULT_NONE;
        }

        edgeai_command_t c;
        c.seq         = tx_seq++;
        c.cmd         = msg.cmd;
        c.score_x1000 = msg.score_x1000;
        c.fault_mask  = msg.fault_mask;

        int n = edgeai_encode_command(frame, sizeof(frame), &c);
        if (n > 0) {
            uart_write_bytes(UART_PORT, frame, (size_t)n);
            g_tx_cmd_cnt.fetch_add(1U, std::memory_order_relaxed);
        }
    }
}

/* --------------------------------------------------------------------------
 * Task 4: Periodic Diagnostics & Resource Monitoring
 * -------------------------------------------------------------------------- */
static void diag_monitor_task(void *arg) {
    (void)arg;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));

        uint32_t inf_cnt = g_inf_count.load(std::memory_order_relaxed);
        uint32_t avg_us  = (inf_cnt > 0U)
                               ? (uint32_t)(g_sum_inf_us.load(std::memory_order_relaxed) / inf_cnt)
                               : 0U;
        iot_monitor_stats_t mstats;
        iot_monitor_get_stats(&mstats);

        UBaseType_t rx_hwm  = g_rx_task_handle  ? uxTaskGetStackHighWaterMark(g_rx_task_handle)  : 0;
        UBaseType_t inf_hwm = g_inf_task_handle ? uxTaskGetStackHighWaterMark(g_inf_task_handle) : 0;
        UBaseType_t tx_hwm  = g_tx_task_handle  ? uxTaskGetStackHighWaterMark(g_tx_task_handle)  : 0;

        ESP_LOGI(
            TAG,
            "DIAG rx=%lu parse_err=%lu crc_err=%lu seq_dup=%lu seq_gap=%lu ovf=%lu "
            "tx=%lu inf_avg=%luus inf_max=%luus heap=%lu hwm(rx=%u,inf=%u,tx=%u) mqtt=(en=%d,up=%d,pub=%lu,drop=%lu)",
            (unsigned long)g_rx_ok_cnt.load(std::memory_order_relaxed),
            (unsigned long)g_rx_parse_err.load(std::memory_order_relaxed),
            (unsigned long)g_rx_crc_err.load(std::memory_order_relaxed),
            (unsigned long)g_rx_seq.dup_count,
            (unsigned long)g_rx_seq.gap_count,
            (unsigned long)g_line_rx.overflow_count,
            (unsigned long)g_tx_cmd_cnt.load(std::memory_order_relaxed),
            (unsigned long)avg_us,
            (unsigned long)g_max_inf_us.load(std::memory_order_relaxed),
            (unsigned long)esp_get_free_heap_size(),
            (unsigned)rx_hwm,
            (unsigned)inf_hwm,
            (unsigned)tx_hwm,
            mstats.enabled ? 1 : 0,
            mstats.mqtt_connected ? 1 : 0,
            (unsigned long)mstats.published_count,
            (unsigned long)mstats.dropped_count);
    }
}

extern "C" void app_main(void) {
    config_store_init_and_load(&g_cfg);

    uart_config_t cfg = {};
    cfg.baud_rate = EDGEAI_UART_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity    = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
#ifdef UART_SCLK_DEFAULT
    cfg.source_clk = UART_SCLK_DEFAULT;
#else
    cfg.source_clk = UART_SCLK_APB;
#endif

    ESP_ERROR_CHECK(uart_driver_install(UART_PORT, UART_RX_BUF_SZ, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(UART_PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(
        UART_PORT, UART_TX_PIN, UART_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    edgeai_line_rx_init(&g_line_rx);
    edgeai_seq_tracker_init(&g_rx_seq);

    g_tel_queue = xQueueCreate(8, sizeof(rx_telemetry_msg_t));
    g_cmd_queue = xQueueCreate(8, sizeof(tx_cmd_msg_t));
    if (g_tel_queue == NULL || g_cmd_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create FreeRTOS queues; restarting");
        esp_restart();
    }

    iot_monitor_start(&g_cfg);

    xTaskCreate(uart_rx_task,      "uart_rx",   3072, NULL, 6, &g_rx_task_handle);
    xTaskCreate(inference_task,    "ai_infer",  4096, NULL, 5, &g_inf_task_handle);
    xTaskCreate(control_tx_task,   "ctrl_tx",   3072, NULL, 5, &g_tx_task_handle);
    xTaskCreate(diag_monitor_task, "diag_mon",  3072, NULL, 2, &g_diag_task_handle);

    ESP_LOGI(TAG, "EdgeAI ESP32 FreeRTOS Engine Ready (V2 CRC-8, MLP 9->16->8->1)");
}
