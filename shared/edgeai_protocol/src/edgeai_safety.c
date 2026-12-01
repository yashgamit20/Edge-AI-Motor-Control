#include "edgeai_safety.h"
#include <math.h>

static float clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

float edgeai_compute_local_risk(float t_motor_c, float t_amb_c, uint16_t vib_hz) {
    if (isnan(t_motor_c) || isnan(t_amb_c)) {
        return 1.0f;
    }
    float dT = t_motor_c - t_amb_c;
    float temp_risk = clamp01((dT - 5.0f) / 30.0f);
    float vib_risk = clamp01(((float)vib_hz - 20.0f) / 200.0f);
    return 0.6f * temp_risk + 0.4f * vib_risk;
}

void edgeai_safety_init(edgeai_safety_ctx_t *ctx, uint32_t now_ms) {
    if (ctx == NULL) {
        return;
    }
    ctx->state = EDGEAI_STATE_INIT;
    ctx->prev_state = EDGEAI_STATE_INIT;
    ctx->init_start_ms = now_ms;
    ctx->hyst_slow_cnt = 0U;
    ctx->hyst_recover_cnt = 0U;
    ctx->hyst_ai_stop_cnt = 0U;
    ctx->active_faults = EDGEAI_FAULT_NONE;
    ctx->local_risk = 0.0f;
    ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
    ctx->motor_enabled = false;
    ctx->emergency_latched = false;
    ctx->transition_count = 0U;
}

static void set_state(edgeai_safety_ctx_t *ctx, edgeai_state_t next_state) {
    if (ctx->state != next_state) {
        ctx->prev_state = ctx->state;
        ctx->state = next_state;
        ctx->transition_count++;
    }
}

edgeai_state_t edgeai_safety_step(edgeai_safety_ctx_t *ctx, const edgeai_safety_input_t *in) {
    if (ctx == NULL || in == NULL) {
        return EDGEAI_STATE_STOP;
    }

    uint16_t faults = EDGEAI_FAULT_NONE;
    bool lm35_ok = in->lm35_valid &&
                   !isnan(in->t_motor_c) &&
                   in->t_motor_c >= EDGEAI_TEMP_MIN_VALID_C &&
                   in->t_motor_c <= EDGEAI_TEMP_MAX_VALID_C;
    bool dht_stale = in->dht_age_ms > EDGEAI_SENSOR_STALE_MS;
    bool dht_ok = in->dht_valid &&
                  !isnan(in->t_amb_c) &&
                  in->t_amb_c >= EDGEAI_TEMP_MIN_VALID_C &&
                  in->t_amb_c <= EDGEAI_TEMP_MAX_VALID_C &&
                  !dht_stale;

    if (!lm35_ok) {
        faults |= EDGEAI_FAULT_LM35_RANGE;
    }
    if (!in->dht_valid || isnan(in->t_amb_c)) {
        faults |= EDGEAI_FAULT_DHT_INVALID;
    }
    if (dht_stale) {
        faults |= EDGEAI_FAULT_SENSOR_STALE;
    }

    /* 1. Startup Initialization State */
    if (ctx->state == EDGEAI_STATE_INIT) {
        ctx->motor_enabled = false;
        ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
        if (lm35_ok && dht_ok) {
            ctx->local_risk = edgeai_compute_local_risk(in->t_motor_c, in->t_amb_c, in->vib_hz);
            set_state(ctx, EDGEAI_STATE_NORMAL);
        } else if ((uint32_t)(in->now_ms - ctx->init_start_ms) >= EDGEAI_INIT_TIMEOUT_MS) {
            ctx->active_faults = faults;
            set_state(ctx, EDGEAI_STATE_SENSOR_FAULT);
            return ctx->state;
        } else {
            ctx->active_faults = faults;
            return ctx->state;
        }
    }

    /* 2. Critical Sensor Health Protection (always overrides remote AI) */
    if (!lm35_ok || !dht_ok) {
        ctx->active_faults = faults;
        ctx->motor_enabled = false;
        ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
        ctx->hyst_recover_cnt = 0U;
        ctx->hyst_slow_cnt = 0U;
        ctx->hyst_ai_stop_cnt = 0U;
        set_state(ctx, EDGEAI_STATE_SENSOR_FAULT);
        return ctx->state;
    }

    ctx->local_risk = edgeai_compute_local_risk(in->t_motor_c, in->t_amb_c, in->vib_hz);
    float delta_t = in->t_motor_c - in->t_amb_c;

    bool hard_overtemp = (in->t_motor_c >= EDGEAI_TEMP_CRIT_C) || (delta_t >= EDGEAI_DELTA_T_CRIT_C);
    bool hard_vib = (in->vib_hz >= EDGEAI_VIB_CRIT_HZ);
    bool hard_risk = (ctx->local_risk >= EDGEAI_RISK_STOP_THRESH);

    if (hard_overtemp) faults |= EDGEAI_FAULT_OVERTEMP;
    if (hard_vib)      faults |= EDGEAI_FAULT_HIGH_VIB;

    /* 3. Local Hard Safety Override (CANNOT be bypassed by ESP32 CMD,NORMAL or CMD,SLOW) */
    if (hard_overtemp || hard_vib || hard_risk) {
        ctx->active_faults = faults;
        ctx->motor_enabled = false;
        ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
        ctx->emergency_latched = true;
        ctx->hyst_recover_cnt = 0U;
        ctx->hyst_slow_cnt = 0U;
        set_state(ctx, EDGEAI_STATE_STOP);
        return ctx->state;
    }

    /* 4. Check ESP32 Link Health */
    bool comm_ok = in->has_remote_cmd && (in->remote_cmd_age_ms <= EDGEAI_COMM_TIMEOUT_MS);
    if (!comm_ok) {
        faults |= EDGEAI_FAULT_COMM_TIMEOUT;
        ctx->active_faults = faults;
        ctx->hyst_ai_stop_cnt = 0U;
        ctx->hyst_recover_cnt = 0U;

        /* If we were stopped (e.g., emergency latched), stay stopped until safe recovery */
        if (ctx->state == EDGEAI_STATE_STOP) {
            if (ctx->local_risk < EDGEAI_RISK_RECOVER_SLOW) {
                /* Wait for explicit recovery cycle count in local degraded slow mode */
                ctx->hyst_recover_cnt++;
                ctx->motor_enabled = false;
                ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
            } else {
                ctx->motor_enabled = false;
            }
            return ctx->state;
        }

        /* Safe degraded operation under COMM_FAULT: slow speed with full local emergency protection */
        ctx->motor_enabled = true;
        ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
        set_state(ctx, EDGEAI_STATE_COMMUNICATION_FAULT);
        return ctx->state;
    }

    /* Include AI anomaly fault flags when remote command is active */
    if (in->remote_cmd == EDGEAI_CMD_SLOW) {
        faults |= EDGEAI_FAULT_AI_ANOMALY_WARN;
    } else if (in->remote_cmd == EDGEAI_CMD_STOP) {
        faults |= EDGEAI_FAULT_AI_ANOMALY_CRIT;
    }
    faults |= (in->remote_fault_mask & (EDGEAI_FAULT_CRC_ERR | EDGEAI_FAULT_AI_ANOMALY_WARN | EDGEAI_FAULT_AI_ANOMALY_CRIT));
    ctx->active_faults = faults;

    /* 5. Remote AI Critical STOP with hysteresis */
    if (in->remote_cmd == EDGEAI_CMD_STOP) {
        ctx->hyst_ai_stop_cnt++;
        ctx->hyst_recover_cnt = 0U;
        if (ctx->hyst_ai_stop_cnt >= EDGEAI_HYST_ESCALATE_COUNT) {
            ctx->motor_enabled = false;
            ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
            set_state(ctx, EDGEAI_STATE_STOP);
            return ctx->state;
        }
    } else {
        ctx->hyst_ai_stop_cnt = 0U;
    }

    /* 6. Controlled Recovery from STOP / SENSOR_FAULT / COMM_FAULT */
    if (ctx->state == EDGEAI_STATE_STOP || ctx->state == EDGEAI_STATE_SENSOR_FAULT) {
        bool can_recover = (ctx->local_risk < EDGEAI_RISK_RECOVER_SLOW) &&
                           (in->remote_cmd != EDGEAI_CMD_STOP);
        if (can_recover) {
            ctx->hyst_recover_cnt++;
            if (ctx->hyst_recover_cnt >= EDGEAI_HYST_RECOVER_COUNT) {
                ctx->hyst_recover_cnt = 0U;
                ctx->emergency_latched = false;
                /* Controlled recovery steps through SLOW first, never straight to full speed */
                ctx->motor_enabled = true;
                ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
                set_state(ctx, EDGEAI_STATE_SLOW);
                return ctx->state;
            }
        } else {
            ctx->hyst_recover_cnt = 0U;
        }
        ctx->motor_enabled = false;
        ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
        return ctx->state;
    }

    if (ctx->state == EDGEAI_STATE_COMMUNICATION_FAULT) {
        bool healthy = (ctx->local_risk < EDGEAI_RISK_RECOVER_SLOW) &&
                       (in->remote_cmd != EDGEAI_CMD_STOP);
        if (healthy) {
            ctx->hyst_recover_cnt++;
            if (ctx->hyst_recover_cnt >= EDGEAI_HYST_RECOVER_COUNT) {
                ctx->hyst_recover_cnt = 0U;
                ctx->motor_enabled = true;
                ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
                set_state(ctx, EDGEAI_STATE_SLOW);
                return ctx->state;
            }
        } else {
            ctx->hyst_recover_cnt = 0U;
        }
        ctx->motor_enabled = true;
        ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
        return ctx->state;
    }

    /* 7. Normal <-> Slow Hysteresis */
    bool want_slow = (in->remote_cmd == EDGEAI_CMD_SLOW) || (ctx->local_risk > EDGEAI_RISK_SLOW_THRESH);
    if (ctx->state == EDGEAI_STATE_NORMAL) {
        ctx->hyst_recover_cnt = 0U;
        if (want_slow) {
            ctx->hyst_slow_cnt++;
            if (ctx->hyst_slow_cnt >= EDGEAI_HYST_ESCALATE_COUNT) {
                ctx->hyst_slow_cnt = 0U;
                ctx->motor_enabled = true;
                ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
                set_state(ctx, EDGEAI_STATE_SLOW);
                return ctx->state;
            }
        } else {
            ctx->hyst_slow_cnt = 0U;
        }
        ctx->motor_enabled = true;
        ctx->target_step_interval_us =
            (ctx->local_risk > EDGEAI_RISK_WARN_THRESH) ? EDGEAI_STEP_MED_US : EDGEAI_STEP_FAST_US;
        return ctx->state;
    }

    /* Currently in EDGEAI_STATE_SLOW */
    ctx->motor_enabled = true;
    ctx->target_step_interval_us = EDGEAI_STEP_SLOW_US;
    if (!want_slow &&
        in->remote_cmd == EDGEAI_CMD_NORMAL &&
        ctx->local_risk < EDGEAI_RISK_RECOVER_NORMAL) {
        ctx->hyst_recover_cnt++;
        if (ctx->hyst_recover_cnt >= EDGEAI_HYST_RECOVER_COUNT) {
            ctx->hyst_recover_cnt = 0U;
            ctx->hyst_slow_cnt = 0U;
            ctx->target_step_interval_us = EDGEAI_STEP_FAST_US;
            set_state(ctx, EDGEAI_STATE_NORMAL);
        }
    } else {
        ctx->hyst_recover_cnt = 0U;
    }

    return ctx->state;
}
