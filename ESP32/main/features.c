#include "features.h"
#include <math.h>

#define DT_ALPHA 0.30f
#define MIN_DT_INTERVAL 0.10
#define VIB_ALPHA 0.30f

static bool s_have_last = false;
static float s_last_t_motor = 0.0f;
static float s_last_vib = 0.0f;
static double s_last_time = 0.0;
static float s_dt_dt_ema = 0.0f;
static float s_dvib_dt_ema = 0.0f;

void features_reset(void) {
  s_have_last = false;
  s_last_t_motor = 0;
  s_last_vib = 0;
  s_last_time = 0;
  s_dt_dt_ema = 0;
  s_dvib_dt_ema = 0;
}

bool features_update(float t_motor, float t_amb, float humidity,
                     unsigned int vib, int motor_on, double t_now_s,
                     features_t *out) {
  if (out == NULL)
    return false;

  out->t_motor = t_motor;
  out->t_amb = t_amb;
  out->humidity = humidity;
  out->delta_t = t_motor - t_amb;
  out->vib = (float)vib;
  out->motor_on = motor_on;

  if (!s_have_last) {
    s_have_last = true;
    s_last_t_motor = t_motor;
    s_last_vib = (float)vib;
    s_last_time = t_now_s;
    s_dt_dt_ema = 0;
    s_dvib_dt_ema = 0;
    out->dt_dt = 0;
    out->dvib_dt = 0;
    return true;
  }

  double dt = t_now_s - s_last_time;
  if (dt < MIN_DT_INTERVAL) {
    out->dt_dt = s_dt_dt_ema;
    out->dvib_dt = s_dvib_dt_ema;
    return false;
  }

  float raw_dt = (t_motor - s_last_t_motor) / (float)dt;
  float raw_dv = ((float)vib - s_last_vib) / (float)dt;

  s_dt_dt_ema = DT_ALPHA * raw_dt + (1.0f - DT_ALPHA) * s_dt_dt_ema;
  s_dvib_dt_ema = VIB_ALPHA * raw_dv + (1.0f - VIB_ALPHA) * s_dvib_dt_ema;

  s_last_t_motor = t_motor;
  s_last_vib = (float)vib;
  s_last_time = t_now_s;

  out->dt_dt = s_dt_dt_ema;
  out->dvib_dt = s_dvib_dt_ema;
  return true;
}