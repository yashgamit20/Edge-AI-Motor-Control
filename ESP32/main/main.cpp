#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "features.h"
#include "model.h"
#include "telemetry.h"

#define UART_PORT UART_NUM_2
#define UART_TX_PIN 17
#define UART_RX_PIN 16
#define UART_BAUD 115200
#define UART_RX_BUF 2048
#define LINE_BUF_SIZE 128

static const char *TAG = "AI";

static Eloquent::ML::Port::MotorAnomalyModel model;

// --------------------------------------------------
// Send command to UNO
// --------------------------------------------------
static void send_command(const char *cmd) {
  char buf[32];
  int n = snprintf(buf, sizeof(buf), "CMD,%s\n", cmd);
  uart_write_bytes(UART_PORT, buf, n);
}

// --------------------------------------------------
// Process one telemetry line
// --------------------------------------------------
static void process_line(const char *line, double t_now_s) {
  telemetry_t tel;
  if (!telemetry_parse(line, &tel))
    return;

  features_t f;
  features_update(tel.t_motor, tel.t_amb, tel.humidity, tel.vib, tel.motor_on,
                  t_now_s, &f);

  // ---- Build scaled feature vector ----
  float x[4];
  x[0] = (f.delta_t - FEAT_MEAN[0]) / FEAT_STD[0];
  x[1] = (f.dt_dt - FEAT_MEAN[1]) / FEAT_STD[1];
  x[2] = (f.vib - FEAT_MEAN[2]) / FEAT_STD[2];
  x[3] = (f.dvib_dt - FEAT_MEAN[3]) / FEAT_STD[3];

  // ---- Predict ----
  int cls = model.predict(x); // 0 = normal, 1 = anomaly

  const char *decision;
  if (cls == 1) {
    decision = "SLOW";
  } else {
    decision = "NORMAL";
  }

  ESP_LOGI(TAG, "T=%.1f Ta=%.1f dT=%.1f dTdt=%.2f Vib=%u dVib=%.1f M=%s -> %s",
           f.t_motor, f.t_amb, f.delta_t, f.dt_dt, (unsigned)f.vib, f.dvib_dt,
           f.motor_on ? "RUN" : "STOP", decision);

  send_command(decision);
}

// --------------------------------------------------
// Main
// --------------------------------------------------
extern "C" void app_main(void) {
  uart_config_t cfg = {};
  cfg.baud_rate = UART_BAUD;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
#ifdef UART_SCLK_DEFAULT
  cfg.source_clk = UART_SCLK_DEFAULT;
#else
  cfg.source_clk = UART_SCLK_APB;
#endif

  ESP_ERROR_CHECK(uart_driver_install(UART_PORT, UART_RX_BUF, 0, 0, NULL, 0));
  ESP_ERROR_CHECK(uart_param_config(UART_PORT, &cfg));
  ESP_ERROR_CHECK(uart_set_pin(UART_PORT, UART_TX_PIN, UART_RX_PIN,
                               UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

  features_reset();
  ESP_LOGI(TAG, "OneClassSVM Edge AI Ready (247 SVs, RBF kernel)");

  static char line[LINE_BUF_SIZE];
  static int line_len = 0;
  uint8_t chunk[128];

  while (1) {
    int n =
        uart_read_bytes(UART_PORT, chunk, sizeof(chunk), pdMS_TO_TICKS(100));
    if (n <= 0)
      continue;

    for (int i = 0; i < n; i++) {
      char c = (char)chunk[i];

      if (c == '\n') {
        line[line_len] = '\0';
        if (line_len > 0 && line[line_len - 1] == '\r')
          line[line_len - 1] = '\0';

        if (line_len > 0) {
          double t = (double)esp_timer_get_time() / 1e6;
          process_line(line, t);
        }
        line_len = 0;
      } else if (c != '\r' && line_len < LINE_BUF_SIZE - 1) {
        line[line_len++] = c;
      } else if (line_len >= LINE_BUF_SIZE - 1) {
        line_len = 0;
      }
    }
  }
}