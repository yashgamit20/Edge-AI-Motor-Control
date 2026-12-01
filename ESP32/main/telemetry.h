#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  float t_motor;    // LM35
  float t_amb;      // DHT11 temperature
  float humidity;   // DHT11 humidity
  unsigned int vib; // vibration pulses/sec
  int motor_on;     // 1 = RUNNING, 0 = STOPPED
} telemetry_t;

bool telemetry_parse(const char *line, telemetry_t *out);

#ifdef __cplusplus
}
#endif

#endif