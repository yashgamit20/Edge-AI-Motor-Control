#ifndef FEATURES_H
#define FEATURES_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  float t_motor;
  float t_amb;
  float humidity;
  float delta_t;
  float dt_dt;
  float vib;
  float dvib_dt;
  int motor_on;
} features_t;

void features_reset(void);

bool features_update(float t_motor, float t_amb, float humidity,
                     unsigned int vib, int motor_on, double t_now_s,
                     features_t *out);

#ifdef __cplusplus
}
#endif

#endif