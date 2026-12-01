#ifndef EDGEAI_SAFETY_H
#define EDGEAI_SAFETY_H

#include <stdbool.h>
#include <stdint.h>
#include "edgeai_config.h"
#include "edgeai_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t now_ms;
    float    t_motor_c;
    float    t_amb_c;
    uint16_t vib_hz;
    bool     lm35_valid;
    bool     dht_valid;
    uint32_t dht_age_ms;
    bool     has_remote_cmd;
    uint8_t  remote_cmd;        /* edgeai_cmd_t */
    uint32_t remote_cmd_age_ms;
    uint16_t remote_fault_mask;
} edgeai_safety_input_t;

typedef struct {
    edgeai_state_t state;
    edgeai_state_t prev_state;
    uint32_t       init_start_ms;
    uint8_t        hyst_slow_cnt;
    uint8_t        hyst_recover_cnt;
    uint8_t        hyst_ai_stop_cnt;
    uint16_t       active_faults;
    float          local_risk;
    uint32_t       target_step_interval_us;
    bool           motor_enabled;
    bool           emergency_latched;
    uint32_t       transition_count;
} edgeai_safety_ctx_t;

float edgeai_compute_local_risk(float t_motor_c, float t_amb_c, uint16_t vib_hz);
void edgeai_safety_init(edgeai_safety_ctx_t *ctx, uint32_t now_ms);
edgeai_state_t edgeai_safety_step(edgeai_safety_ctx_t *ctx, const edgeai_safety_input_t *in);

#ifdef __cplusplus
}
#endif

#endif /* EDGEAI_SAFETY_H */
