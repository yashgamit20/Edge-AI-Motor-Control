#ifndef FEATURES_H
#define FEATURES_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EDGEAI_FEAT_WINDOW_SIZE      10
#define EDGEAI_FEAT_BASELINE_SAMPLES 15
#define EDGEAI_FEAT_COUNT            9

typedef struct {
    float    t_motor;
    float    t_amb;
    float    humidity;
    float    delta_t;
    float    dt_dev;
    float    dt_dt;
    float    vib;
    float    dvib_dt;
    float    dt_std10;
    float    vib_mean10;
    float    vib_std10;
    float    vib_max10;
    float    dvib_abs_mean10;
    int      motor_on;
    float    vec[EDGEAI_FEAT_COUNT];
} features_t;

typedef struct {
    bool     have_last;
    float    last_t_motor;
    float    last_vib;
    double   last_time;
    float    dt_dt_ema;
    float    dvib_dt_ema;

    float    baseline_sum;
    uint16_t baseline_count;
    float    baseline_dt;

    float    win_dt[EDGEAI_FEAT_WINDOW_SIZE];
    float    win_vib[EDGEAI_FEAT_WINDOW_SIZE];
    float    win_abs_dvib[EDGEAI_FEAT_WINDOW_SIZE];
    uint8_t  win_pos;
    uint8_t  win_count;
} features_ctx_t;

void features_init(features_ctx_t *ctx);

bool features_update(
    features_ctx_t *ctx,
    float           t_motor,
    float           t_amb,
    float           humidity,
    unsigned int    vib,
    int             motor_on,
    double          t_now_s,
    features_t     *out);

/* Helper to push pre-computed derivatives (for host replay testing of .log files) */
void features_push_window_sample(
    features_ctx_t *ctx,
    float           delta_t,
    float           dt_dt,
    float           vib,
    float           dvib_dt,
    features_t     *out);

#ifdef __cplusplus
}
#endif

#endif /* FEATURES_H */
