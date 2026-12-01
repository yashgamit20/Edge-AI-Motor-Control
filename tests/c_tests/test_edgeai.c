#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "edgeai_protocol.h"
#include "edgeai_safety.h"
#include "features.h"
#include "model.h"

static int g_tests_run = 0;

#define RUN_TEST(fn) do { \
    fn(); \
    g_tests_run++; \
    printf("  [PASS] %s\n", #fn); \
} while (0)

static void test_crc_and_telemetry_roundtrip(void) {
    edgeai_telemetry_t in = {
        .seq = 42,
        .t_motor_x100 = 3125,
        .t_amb_x100 = 2540,
        .hum_x100 = 5510,
        .vib_hz = 18,
        .motor_running = EDGEAI_MOTOR_RUNNING,
        .safety_state = EDGEAI_STATE_NORMAL,
        .fault_mask = EDGEAI_FAULT_NONE
    };
    char buf[EDGEAI_MAX_LINE_LEN];
    int n = edgeai_encode_telemetry(buf, sizeof(buf), &in);
    assert(n > 10);
    assert(buf[n - 1] == '\n');
    buf[n - 1] = '\0'; /* Strip trailing newline like line_rx_push */

    edgeai_telemetry_t out;
    edgeai_parse_status_t st = edgeai_parse_telemetry(buf, &out);
    assert(st == EDGEAI_PARSE_OK);
    assert(out.seq == in.seq);
    assert(out.t_motor_x100 == in.t_motor_x100);
    assert(out.t_amb_x100 == in.t_amb_x100);
    assert(out.hum_x100 == in.hum_x100);
    assert(out.vib_hz == in.vib_hz);
    assert(out.motor_running == in.motor_running);
    assert(out.safety_state == in.safety_state);
    assert(out.fault_mask == in.fault_mask);
}

static void test_command_roundtrip(void) {
    edgeai_command_t in = {
        .seq = 65535,
        .cmd = EDGEAI_CMD_STOP,
        .score_x1000 = 912,
        .fault_mask = EDGEAI_FAULT_AI_ANOMALY_CRIT
    };
    char buf[EDGEAI_MAX_LINE_LEN];
    int n = edgeai_encode_command(buf, sizeof(buf), &in);
    assert(n > 10);
    buf[n - 1] = '\0';

    edgeai_command_t out;
    assert(edgeai_parse_command(buf, &out) == EDGEAI_PARSE_OK);
    assert(out.seq == 65535);
    assert(out.cmd == EDGEAI_CMD_STOP);
    assert(out.score_x1000 == 912);
    assert(out.fault_mask == EDGEAI_FAULT_AI_ANOMALY_CRIT);
}

static void test_malformed_and_corrupted_packets(void) {
    edgeai_telemetry_t tel;
    edgeai_command_t cmd;

    /* Bad prefix */
    assert(edgeai_parse_telemetry("V2,TEL,1,2500,2500,5000,5,1,1,0*00", &tel) == EDGEAI_PARSE_ERR_PREFIX);
    /* Wrong version */
    char v1_payload[] = "V1,TEL,1,2500,2500,5000,5,1,1,0";
    uint8_t crc = edgeai_crc8((const uint8_t *)v1_payload, strlen(v1_payload));
    char bad_ver[128];
    snprintf(bad_ver, sizeof(bad_ver), "$%s*%02X", v1_payload, (unsigned)crc);
    assert(edgeai_parse_telemetry(bad_ver, &tel) == EDGEAI_PARSE_ERR_VERSION);

    /* Corrupted CRC */
    edgeai_telemetry_t valid = {1, 2500, 2400, 5000, 10, 1, 1, 0};
    char frame[128];
    int n = edgeai_encode_telemetry(frame, sizeof(frame), &valid);
    frame[n - 1] = '\0';
    frame[10] = (frame[10] == '2') ? '3' : '2'; /* Flip 1 byte */
    assert(edgeai_parse_telemetry(frame, &tel) == EDGEAI_PARSE_ERR_CRC_MISMATCH);

    /* Non-numeric garbage with valid CRC must still fail range/strict parse */
    char bad_num_payload[] = "V2,TEL,1,abc,2400,5000,10,1,1,0";
    crc = edgeai_crc8((const uint8_t *)bad_num_payload, strlen(bad_num_payload));
    snprintf(frame, sizeof(frame), "$%s*%02X", bad_num_payload, (unsigned)crc);
    assert(edgeai_parse_telemetry(frame, &tel) == EDGEAI_PARSE_ERR_RANGE);

    /* Empty CSV field with valid CRC */
    char empty_field[] = "V2,CMD,1,,500,0";
    crc = edgeai_crc8((const uint8_t *)empty_field, strlen(empty_field));
    snprintf(frame, sizeof(frame), "$%s*%02X", empty_field, (unsigned)crc);
    assert(edgeai_parse_command(frame, &cmd) == EDGEAI_PARSE_ERR_RANGE);

    /* Out-of-range command enum */
    char bad_cmd[] = "V2,CMD,1,9,500,0";
    crc = edgeai_crc8((const uint8_t *)bad_cmd, strlen(bad_cmd));
    snprintf(frame, sizeof(frame), "$%s*%02X", bad_cmd, (unsigned)crc);
    assert(edgeai_parse_command(frame, &cmd) == EDGEAI_PARSE_ERR_RANGE);
}

static void test_rx_overflow_tail_injection_blocked(void) {
    edgeai_line_rx_t rx;
    edgeai_line_rx_init(&rx);

    edgeai_command_t evil = {1, EDGEAI_CMD_STOP, 999, 0};
    char evil_frame[128];
    edgeai_encode_command(evil_frame, sizeof(evil_frame), &evil);

    char out[EDGEAI_MAX_LINE_LEN];
    /* Feed 200 junk chars followed by valid STOP command without newline in between */
    for (int i = 0; i < 200; i++) {
        assert(!edgeai_line_rx_push(&rx, 'A', out, sizeof(out)));
    }
    for (size_t i = 0; evil_frame[i] != '\0'; i++) {
        /* Must NEVER emit a frame from the overflowed line! */
        assert(!edgeai_line_rx_push(&rx, evil_frame[i], out, sizeof(out)));
    }
    assert(rx.overflow_count == 1U);

    /* Subsequent clean frame must work normally */
    edgeai_command_t ok = {2, EDGEAI_CMD_NORMAL, 100, 0};
    char ok_frame[128];
    edgeai_encode_command(ok_frame, sizeof(ok_frame), &ok);
    bool got = false;
    for (size_t i = 0; ok_frame[i] != '\0'; i++) {
        if (edgeai_line_rx_push(&rx, ok_frame[i], out, sizeof(out))) {
            got = true;
        }
    }
    assert(got);
    edgeai_command_t parsed;
    assert(edgeai_parse_command(out, &parsed) == EDGEAI_PARSE_OK);
    assert(parsed.seq == 2 && parsed.cmd == EDGEAI_CMD_NORMAL);
}

static void test_sequence_tracker(void) {
    edgeai_seq_tracker_t tr;
    edgeai_seq_tracker_init(&tr);

    assert(edgeai_seq_check(&tr, 0) == EDGEAI_SEQ_OK);
    assert(edgeai_seq_check(&tr, 1) == EDGEAI_SEQ_OK);
    assert(edgeai_seq_check(&tr, 1) == EDGEAI_SEQ_DUPLICATE);
    assert(edgeai_seq_check(&tr, 4) == EDGEAI_SEQ_GAP);
    assert(tr.dup_count == 1U);
    assert(tr.gap_count == 2U);

    /* Wraparound 65535 -> 0 */
    edgeai_seq_tracker_init(&tr);
    assert(edgeai_seq_check(&tr, 65535) == EDGEAI_SEQ_OK);
    assert(edgeai_seq_check(&tr, 0) == EDGEAI_SEQ_OK);

    /* Peer reboot resync (e.g. 500 -> 0) */
    edgeai_seq_tracker_init(&tr);
    assert(edgeai_seq_check(&tr, 500) == EDGEAI_SEQ_OK);
    assert(edgeai_seq_check(&tr, 0) == EDGEAI_SEQ_RESYNC);
    assert(tr.resync_count == 1U);
}

static void test_safety_init_and_sensor_fault(void) {
    edgeai_safety_ctx_t ctx;
    edgeai_safety_init(&ctx, 0);
    assert(ctx.state == EDGEAI_STATE_INIT);
    assert(!ctx.motor_enabled);

    /* Invalid sensors within init grace stay in INIT */
    edgeai_safety_input_t in = {
        .now_ms = 1000, .t_motor_c = 25.0f, .t_amb_c = 25.0f, .vib_hz = 5,
        .lm35_valid = false, .dht_valid = false, .dht_age_ms = 0,
        .has_remote_cmd = false, .remote_cmd = EDGEAI_CMD_NORMAL,
        .remote_cmd_age_ms = 0, .remote_fault_mask = 0
    };
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_INIT);
    assert(!ctx.motor_enabled);

    /* Timeout during INIT -> SENSOR_FAULT */
    in.now_ms = EDGEAI_INIT_TIMEOUT_MS + 100;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_SENSOR_FAULT);
    assert(!ctx.motor_enabled);
    assert((ctx.active_faults & EDGEAI_FAULT_LM35_RANGE) != 0);

    /* Valid sensors -> controlled recovery through SLOW first */
    in.lm35_valid = true;
    in.dht_valid = true;
    in.has_remote_cmd = true;
    in.remote_cmd_age_ms = 100;
    for (uint8_t i = 0; i < EDGEAI_HYST_RECOVER_COUNT - 1U; i++) {
        in.now_ms += 100;
        assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_SENSOR_FAULT);
    }
    in.now_ms += 100;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_SLOW);
    assert(ctx.motor_enabled);

    /* Stale DHT -> immediate SENSOR_FAULT */
    in.dht_age_ms = EDGEAI_SENSOR_STALE_MS + 1;
    in.now_ms += 100;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_SENSOR_FAULT);
    assert(!ctx.motor_enabled);
}

static void test_emergency_stop_overrides_ai_slow_and_normal(void) {
    edgeai_safety_ctx_t ctx;
    edgeai_safety_init(&ctx, 0);

    edgeai_safety_input_t in = {
        .now_ms = 100, .t_motor_c = 26.0f, .t_amb_c = 25.0f, .vib_hz = 10,
        .lm35_valid = true, .dht_valid = true, .dht_age_ms = 100,
        .has_remote_cmd = true, .remote_cmd = EDGEAI_CMD_NORMAL,
        .remote_cmd_age_ms = 50, .remote_fault_mask = 0
    };
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_NORMAL);
    assert(ctx.motor_enabled);

    /* Even if ESP32 sends CMD,SLOW (previously bypassed emergency stop!), local overtemp MUST STOP! */
    in.now_ms = 200;
    in.t_motor_c = 66.0f; /* >= EDGEAI_TEMP_CRIT_C */
    in.remote_cmd = EDGEAI_CMD_SLOW;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_STOP);
    assert(!ctx.motor_enabled);
    assert(ctx.emergency_latched);
    assert((ctx.active_faults & EDGEAI_FAULT_OVERTEMP) != 0);

    /* Remote CMD,NORMAL while still hot CANNOT resume motor */
    in.now_ms = 300;
    in.remote_cmd = EDGEAI_CMD_NORMAL;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_STOP);
    assert(!ctx.motor_enabled);
}

static void test_hysteresis_and_comm_timeout(void) {
    edgeai_safety_ctx_t ctx;
    edgeai_safety_init(&ctx, 0);

    edgeai_safety_input_t in = {
        .now_ms = 100, .t_motor_c = 25.0f, .t_amb_c = 25.0f, .vib_hz = 5,
        .lm35_valid = true, .dht_valid = true, .dht_age_ms = 100,
        .has_remote_cmd = true, .remote_cmd = EDGEAI_CMD_NORMAL,
        .remote_cmd_age_ms = 50, .remote_fault_mask = 0
    };
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_NORMAL);

    /* Single noisy SLOW command must NOT immediately drop to SLOW */
    in.now_ms = 200;
    in.remote_cmd = EDGEAI_CMD_SLOW;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_NORMAL);

    /* Second consecutive SLOW command -> SLOW */
    in.now_ms = 300;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_SLOW);
    assert(ctx.target_step_interval_us == EDGEAI_STEP_SLOW_US);

    /* Recovering SLOW -> NORMAL requires EDGEAI_HYST_RECOVER_COUNT (5) consecutive normals */
    in.remote_cmd = EDGEAI_CMD_NORMAL;
    for (uint8_t i = 0; i < EDGEAI_HYST_RECOVER_COUNT - 1U; i++) {
        in.now_ms += 100;
        assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_SLOW);
    }
    in.now_ms += 100;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_NORMAL);

    /* Communication timeout -> COMMUNICATION_FAULT (safe slow degraded mode) */
    in.now_ms += 100;
    in.remote_cmd_age_ms = EDGEAI_COMM_TIMEOUT_MS + 100;
    assert(edgeai_safety_step(&ctx, &in) == EDGEAI_STATE_COMMUNICATION_FAULT);
    assert(ctx.motor_enabled);
    assert(ctx.target_step_interval_us == EDGEAI_STEP_SLOW_US);
    assert((ctx.active_faults & EDGEAI_FAULT_COMM_TIMEOUT) != 0);
}

static void test_features_extraction(void) {
    features_ctx_t fctx;
    features_init(&fctx);
    features_t f;

    assert(features_update(&fctx, 24.0f, 25.0f, 50.0f, 10U, 1, 1.0, &f));
    assert(fabsf(f.dt_dev - 0.0f) < 1e-5f); /* First sample baseline == delta_t */

    /* Too-soon update (< 0.10s) must return false */
    assert(!features_update(&fctx, 25.0f, 25.0f, 50.0f, 12U, 1, 1.05, &f));

    /* Second sample after 1.0s */
    assert(features_update(&fctx, 26.0f, 25.0f, 50.0f, 20U, 1, 2.0, &f));
    /* delta_t values = [-1.0, +1.0], baseline = 0.0 -> dt_dev = +1.0, dt_std10 = 1.0 */
    assert(fabsf(f.dt_dev - 1.0f) < 1e-5f);
    assert(fabsf(f.dt_std10 - 1.0f) < 1e-5f);
    assert(fabsf(f.vib_mean10 - 15.0f) < 1e-5f);
    assert(fabsf(f.vib_max10 - 20.0f) < 1e-5f);

    /* Model inference returns valid probability in [0, 1] */
    float score = edgeai_model_predict_score(f.vec);
    assert(score >= 0.0f && score <= 1.0f);
}

int main(void) {
    printf("Running EdgeAI Host C Unit Tests...\n");
    RUN_TEST(test_crc_and_telemetry_roundtrip);
    RUN_TEST(test_command_roundtrip);
    RUN_TEST(test_malformed_and_corrupted_packets);
    RUN_TEST(test_rx_overflow_tail_injection_blocked);
    RUN_TEST(test_sequence_tracker);
    RUN_TEST(test_safety_init_and_sensor_fault);
    RUN_TEST(test_emergency_stop_overrides_ai_slow_and_normal);
    RUN_TEST(test_hysteresis_and_comm_timeout);
    RUN_TEST(test_features_extraction);
    printf("All %d C unit tests PASSED.\n", g_tests_run);
    return 0;
}
