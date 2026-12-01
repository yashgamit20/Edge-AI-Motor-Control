/*
 * Host Parity & Closed-Loop Simulation Replay Harness.
 *
 * Modes:
 *   --parity <csv_path>   : Reads 9-feature rows from stdin/file, outputs C model scores.
 *   --replay <log_path>   : Replays a recorded .log file through C feature extractor,
 *                           C MLP model, and C UNO safety FSM, reporting state counts
 *                           and per-sample inference latency.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "edgeai_protocol.h"
#include "edgeai_safety.h"
#include "features.h"
#include "model.h"

static int run_parity(const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "Cannot open parity CSV: %s\n", path);
        return 1;
    }
    char line[512];
    while (fgets(line, sizeof(line), fp)) {
        float v[EDGEAI_NUM_FEATURES];
        int parsed = sscanf(
            line, "%f,%f,%f,%f,%f,%f,%f,%f,%f",
            &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]);
        if (parsed != EDGEAI_NUM_FEATURES) {
            continue;
        }
        float score = edgeai_model_predict_score(v);
        int cls = (score >= 0.5f) ? 1 : 0;
        printf("%.7f,%d\n", score, cls);
    }
    fclose(fp);
    return 0;
}

static int run_replay(const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "Cannot open log file: %s\n", path);
        return 1;
    }

    features_ctx_t fctx;
    features_init(&fctx);

    edgeai_safety_ctx_t safety;
    edgeai_safety_init(&safety, 0);

    edgeai_line_rx_t rx_uno, rx_esp;
    edgeai_line_rx_init(&rx_uno);
    edgeai_line_rx_init(&rx_esp);

    uint32_t total = 0, normal_cnt = 0, slow_cnt = 0, stop_cnt = 0;
    uint32_t ai_warn_cnt = 0, ai_crit_cnt = 0;
    uint16_t seq = 0;
    uint32_t now_ms = 1000;

    char line[512];
    struct timespec ts0, ts1;
    double total_ns = 0.0;

    while (fgets(line, sizeof(line), fp)) {
        const char *p_t = strstr(line, "T=");
        if (!p_t) continue;

        float t_m = 0, t_a = 0, d_t = 0, dtdt = 0, dvib = 0;
        unsigned int vib = 0;
        char m_str[16] = {0};
        if (sscanf(p_t, "T=%f Ta=%f dT=%f dTdt=%f Vib=%u dVib=%f M=%15s",
                   &t_m, &t_a, &d_t, &dtdt, &vib, &dvib, m_str) != 7) {
            continue;
        }

        /* Step 1: Encode telemetry from UNO -> UART -> ESP32 */
        edgeai_telemetry_t tel = {
            .seq = seq++,
            .t_motor_x100 = (int32_t)(t_m * 100.0f),
            .t_amb_x100 = (int32_t)(t_a * 100.0f),
            .hum_x100 = 5000,
            .vib_hz = (uint16_t)vib,
            .motor_running = (strcmp(m_str, "RUN") == 0) ? 1 : 0,
            .safety_state = (uint8_t)safety.state,
            .fault_mask = safety.active_faults
        };
        char tel_frame[EDGEAI_MAX_LINE_LEN];
        int tn = edgeai_encode_telemetry(tel_frame, sizeof(tel_frame), &tel);
        if (tn <= 0) return 2;

        char rx_buf[EDGEAI_MAX_LINE_LEN];
        bool got_tel = false;
        for (int i = 0; i < tn; i++) {
            if (edgeai_line_rx_push(&rx_esp, tel_frame[i], rx_buf, sizeof(rx_buf))) {
                got_tel = true;
            }
        }
        if (!got_tel) return 3;

        edgeai_telemetry_t parsed_tel;
        if (edgeai_parse_telemetry(rx_buf, &parsed_tel) != EDGEAI_PARSE_OK) return 4;

        /* Step 2: ESP32 Feature extraction + MLP inference */
        features_t f;
        features_push_window_sample(&fctx, d_t, dtdt, (float)vib, dvib, &f);

        clock_gettime(CLOCK_MONOTONIC, &ts0);
        float score = edgeai_model_predict_score(f.vec);
        clock_gettime(CLOCK_MONOTONIC, &ts1);
        total_ns += (double)(ts1.tv_sec - ts0.tv_sec) * 1e9 + (double)(ts1.tv_nsec - ts0.tv_nsec);

        uint8_t cmd_code = EDGEAI_CMD_NORMAL;
        if (score >= 0.85f) {
            cmd_code = EDGEAI_CMD_STOP;
            ai_crit_cnt++;
        } else if (score >= 0.50f) {
            cmd_code = EDGEAI_CMD_SLOW;
            ai_warn_cnt++;
        }

        /* Step 3: Encode command ESP32 -> UART -> UNO */
        edgeai_command_t cmd = {
            .seq = parsed_tel.seq,
            .cmd = cmd_code,
            .score_x1000 = (uint16_t)(score * 1000.0f),
            .fault_mask = 0
        };
        char cmd_frame[EDGEAI_MAX_LINE_LEN];
        int cn = edgeai_encode_command(cmd_frame, sizeof(cmd_frame), &cmd);
        if (cn <= 0) return 5;

        bool got_cmd = false;
        for (int i = 0; i < cn; i++) {
            if (edgeai_line_rx_push(&rx_uno, cmd_frame[i], rx_buf, sizeof(rx_buf))) {
                got_cmd = true;
            }
        }
        if (!got_cmd) return 6;

        edgeai_command_t parsed_cmd;
        if (edgeai_parse_command(rx_buf, &parsed_cmd) != EDGEAI_PARSE_OK) return 7;

        /* Step 4: UNO Safety FSM evaluation */
        edgeai_safety_input_t sin = {
            .now_ms = now_ms,
            .t_motor_c = t_m,
            .t_amb_c = t_a,
            .vib_hz = (uint16_t)vib,
            .lm35_valid = true,
            .dht_valid = true,
            .dht_age_ms = 500,
            .has_remote_cmd = true,
            .remote_cmd = parsed_cmd.cmd,
            .remote_cmd_age_ms = 20,
            .remote_fault_mask = parsed_cmd.fault_mask
        };
        edgeai_state_t st = edgeai_safety_step(&safety, &sin);
        if (st == EDGEAI_STATE_NORMAL) normal_cnt++;
        else if (st == EDGEAI_STATE_SLOW) slow_cnt++;
        else if (st == EDGEAI_STATE_STOP) stop_cnt++;

        total++;
        now_ms += 1000;
    }

    fclose(fp);
    double avg_ns = (total > 0) ? (total_ns / (double)total) : 0.0;
    printf(
        "REPLAY file=%s rows=%u normal=%u slow=%u stop=%u ai_warn=%u ai_crit=%u host_avg_ns=%.1f\n",
        path, total, normal_cnt, slow_cnt, stop_cnt, ai_warn_cnt, ai_crit_cnt, avg_ns);
    return (total > 0) ? 0 : 8;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s --parity <csv> | --replay <log>\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "--parity") == 0) {
        return run_parity(argv[2]);
    }
    if (strcmp(argv[1], "--replay") == 0) {
        return run_replay(argv[2]);
    }
    return 2;
}
