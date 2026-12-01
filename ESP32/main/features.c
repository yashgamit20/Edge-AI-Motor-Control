#include "features.h"
#include <math.h>
#include <string.h>

#define DT_ALPHA        0.30f
#define VIB_ALPHA       0.30f
#define MIN_DT_INTERVAL 0.10

void features_init(features_ctx_t *ctx) {
    if (ctx == NULL) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
}

static void compute_window_stats(
    features_ctx_t *ctx,
    float           delta_t,
    float           dt_dt,
    float           vib_f,
    float           dvib_dt,
    features_t     *out) {
    if (ctx->baseline_count < EDGEAI_FEAT_BASELINE_SAMPLES) {
        ctx->baseline_sum += delta_t;
        ctx->baseline_count++;
        ctx->baseline_dt = ctx->baseline_sum / (float)ctx->baseline_count;
    }

    float dt_dev = delta_t - ctx->baseline_dt;

    uint8_t idx = ctx->win_pos;
    ctx->win_dt[idx]       = delta_t;
    ctx->win_vib[idx]      = vib_f;
    ctx->win_abs_dvib[idx] = fabsf(dvib_dt);
    ctx->win_pos = (uint8_t)((idx + 1U) % EDGEAI_FEAT_WINDOW_SIZE);
    if (ctx->win_count < EDGEAI_FEAT_WINDOW_SIZE) {
        ctx->win_count++;
    }

    uint8_t n = ctx->win_count;
    float sum_dt = 0.0f, sum_vib = 0.0f, sum_abs_dvib = 0.0f;
    float max_vib = ctx->win_vib[0];
    for (uint8_t i = 0; i < n; i++) {
        sum_dt       += ctx->win_dt[i];
        sum_vib      += ctx->win_vib[i];
        sum_abs_dvib += ctx->win_abs_dvib[i];
        if (ctx->win_vib[i] > max_vib) {
            max_vib = ctx->win_vib[i];
        }
    }

    float mean_dt  = sum_dt / (float)n;
    float mean_vib = sum_vib / (float)n;

    float var_dt = 0.0f, var_vib = 0.0f;
    for (uint8_t i = 0; i < n; i++) {
        float d_dt  = ctx->win_dt[i] - mean_dt;
        float d_vib = ctx->win_vib[i] - mean_vib;
        var_dt  += d_dt * d_dt;
        var_vib += d_vib * d_vib;
    }

    float dt_std10        = sqrtf(var_dt / (float)n);
    float vib_std10       = sqrtf(var_vib / (float)n);
    float dvib_abs_mean10 = sum_abs_dvib / (float)n;

    out->delta_t         = delta_t;
    out->dt_dev          = dt_dev;
    out->dt_dt           = dt_dt;
    out->vib             = vib_f;
    out->dvib_dt         = dvib_dt;
    out->dt_std10        = dt_std10;
    out->vib_mean10      = mean_vib;
    out->vib_std10       = vib_std10;
    out->vib_max10       = max_vib;
    out->dvib_abs_mean10 = dvib_abs_mean10;

    out->vec[0] = dt_dev;
    out->vec[1] = dt_dt;
    out->vec[2] = vib_f;
    out->vec[3] = dvib_dt;
    out->vec[4] = dt_std10;
    out->vec[5] = mean_vib;
    out->vec[6] = vib_std10;
    out->vec[7] = max_vib;
    out->vec[8] = dvib_abs_mean10;
}

bool features_update(
    features_ctx_t *ctx,
    float           t_motor,
    float           t_amb,
    float           humidity,
    unsigned int    vib,
    int             motor_on,
    double          t_now_s,
    features_t     *out) {
    if (ctx == NULL || out == NULL) {
        return false;
    }

    float delta_t = t_motor - t_amb;
    float vib_f   = (float)vib;

    out->t_motor  = t_motor;
    out->t_amb    = t_amb;
    out->humidity = humidity;
    out->motor_on = motor_on;

    if (!ctx->have_last) {
        ctx->have_last    = true;
        ctx->last_t_motor = t_motor;
        ctx->last_vib     = vib_f;
        ctx->last_time    = t_now_s;
        ctx->dt_dt_ema    = 0.0f;
        ctx->dvib_dt_ema  = 0.0f;
        compute_window_stats(ctx, delta_t, 0.0f, vib_f, 0.0f, out);
        return true;
    }

    double dt = t_now_s - ctx->last_time;
    if (dt < MIN_DT_INTERVAL) {
        return false;
    }

    float raw_dt = (t_motor - ctx->last_t_motor) / (float)dt;
    float raw_dv = (vib_f - ctx->last_vib) / (float)dt;

    ctx->dt_dt_ema   = DT_ALPHA * raw_dt + (1.0f - DT_ALPHA) * ctx->dt_dt_ema;
    ctx->dvib_dt_ema = VIB_ALPHA * raw_dv + (1.0f - VIB_ALPHA) * ctx->dvib_dt_ema;

    ctx->last_t_motor = t_motor;
    ctx->last_vib     = vib_f;
    ctx->last_time    = t_now_s;

    compute_window_stats(ctx, delta_t, ctx->dt_dt_ema, vib_f, ctx->dvib_dt_ema, out);
    return true;
}

void features_push_window_sample(
    features_ctx_t *ctx,
    float           delta_t,
    float           dt_dt,
    float           vib,
    float           dvib_dt,
    features_t     *out) {
    if (ctx == NULL || out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    compute_window_stats(ctx, delta_t, dt_dt, vib, dvib_dt, out);
}
