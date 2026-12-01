#include "edgeai_protocol.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t edgeai_crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0x00U;
    if (data == NULL) {
        return 0U;
    }
    for (size_t i = 0U; i < len; i++) {
        crc ^= data[i];
        for (uint8_t bit = 0U; bit < 8U; bit++) {
            if ((crc & 0x80U) != 0U) {
                crc = (uint8_t)((crc << 1U) ^ 0x07U);
            } else {
                crc = (uint8_t)(crc << 1U);
            }
        }
    }
    return crc;
}

void edgeai_line_rx_init(edgeai_line_rx_t *rx) {
    if (rx == NULL) {
        return;
    }
    rx->len = 0U;
    rx->overflow_discard = false;
    rx->overflow_count = 0U;
    rx->buf[0] = '\0';
}

bool edgeai_line_rx_push(edgeai_line_rx_t *rx, char ch, char *out_line, size_t out_cap) {
    if (rx == NULL || out_line == NULL || out_cap == 0U) {
        return false;
    }

    if (ch == '\r') {
        return false;
    }

    if (ch == '\n') {
        if (rx->overflow_discard) {
            rx->overflow_discard = false;
            rx->len = 0U;
            return false;
        }
        if (rx->len == 0U) {
            return false;
        }
        rx->buf[rx->len] = '\0';
        size_t copy_len = (rx->len < (out_cap - 1U)) ? rx->len : (out_cap - 1U);
        memcpy(out_line, rx->buf, copy_len);
        out_line[copy_len] = '\0';
        rx->len = 0U;
        return (copy_len == (size_t)strlen(rx->buf));
    }

    if (rx->overflow_discard) {
        return false;
    }

    if (rx->len < (EDGEAI_MAX_LINE_LEN - 1U)) {
        rx->buf[rx->len++] = ch;
    } else {
        rx->overflow_discard = true;
        rx->overflow_count++;
        rx->len = 0U;
    }
    return false;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static bool parse_strict_i32(const char *tok, int32_t min_v, int32_t max_v, int32_t *out) {
    if (tok == NULL || *tok == '\0' || out == NULL) {
        return false;
    }
    errno = 0;
    char *end = NULL;
    long val = strtol(tok, &end, 10);
    if (errno != 0 || end == tok || *end != '\0') {
        return false;
    }
    if (val < (long)min_v || val > (long)max_v) {
        return false;
    }
    *out = (int32_t)val;
    return true;
}

static bool parse_strict_u32(const char *tok, uint32_t min_v, uint32_t max_v, uint32_t *out) {
    if (tok == NULL || *tok == '\0' || tok[0] == '-' || out == NULL) {
        return false;
    }
    errno = 0;
    char *end = NULL;
    unsigned long val = strtoul(tok, &end, 10);
    if (errno != 0 || end == tok || *end != '\0') {
        return false;
    }
    if (val < (unsigned long)min_v || val > (unsigned long)max_v) {
        return false;
    }
    *out = (uint32_t)val;
    return true;
}

/* Splits comma-separated fields strictly without collapsing empty tokens (unlike strtok) */
static int split_csv_strict(char *str, char *fields[], int max_fields) {
    int count = 0;
    char *p = str;
    while (count < max_fields) {
        fields[count++] = p;
        char *comma = strchr(p, ',');
        if (comma == NULL) {
            break;
        }
        *comma = '\0';
        p = comma + 1;
    }
    if (strchr(fields[count - 1], ',') != NULL) {
        return -1;
    }
    return count;
}

static edgeai_parse_status_t extract_verified_payload(
    const char *line, char *payload_out, size_t payload_cap) {
    if (line == NULL || payload_out == NULL || payload_cap < 8U) {
        return EDGEAI_PARSE_ERR_NULL;
    }
    if (line[0] != '$') {
        return EDGEAI_PARSE_ERR_PREFIX;
    }
    const char *star = strchr(line + 1, '*');
    if (star == NULL) {
        return EDGEAI_PARSE_ERR_CRC_FORMAT;
    }
    int hi = hex_nibble(star[1]);
    int lo = hex_nibble(star[2]);
    if (hi < 0 || lo < 0 || star[3] != '\0') {
        return EDGEAI_PARSE_ERR_CRC_FORMAT;
    }
    uint8_t expected_crc = (uint8_t)((hi << 4) | lo);
    size_t payload_len = (size_t)(star - (line + 1));
    if (payload_len == 0U || payload_len >= payload_cap) {
        return EDGEAI_PARSE_ERR_FIELDS;
    }
    uint8_t actual_crc = edgeai_crc8((const uint8_t *)(line + 1), payload_len);
    if (actual_crc != expected_crc) {
        return EDGEAI_PARSE_ERR_CRC_MISMATCH;
    }
    memcpy(payload_out, line + 1, payload_len);
    payload_out[payload_len] = '\0';
    return EDGEAI_PARSE_OK;
}

int edgeai_encode_telemetry(char *out, size_t cap, const edgeai_telemetry_t *tel) {
    if (out == NULL || tel == NULL || cap < 16U) {
        return -1;
    }
    char payload[EDGEAI_MAX_LINE_LEN];
    int plen = snprintf(
        payload, sizeof(payload),
        "V%u,TEL,%u,%ld,%ld,%ld,%u,%u,%u,%u",
        (unsigned)EDGEAI_PROTO_VERSION,
        (unsigned)tel->seq,
        (long)tel->t_motor_x100,
        (long)tel->t_amb_x100,
        (long)tel->hum_x100,
        (unsigned)tel->vib_hz,
        (unsigned)tel->motor_running,
        (unsigned)tel->safety_state,
        (unsigned)tel->fault_mask);
    if (plen < 0 || (size_t)plen >= sizeof(payload)) {
        return -1;
    }
    uint8_t crc = edgeai_crc8((const uint8_t *)payload, (size_t)plen);
    int total = snprintf(out, cap, "$%s*%02X\n", payload, (unsigned)crc);
    if (total < 0 || (size_t)total >= cap) {
        return -1;
    }
    return total;
}

int edgeai_encode_command(char *out, size_t cap, const edgeai_command_t *cmd) {
    if (out == NULL || cmd == NULL || cap < 16U) {
        return -1;
    }
    char payload[EDGEAI_MAX_LINE_LEN];
    int plen = snprintf(
        payload, sizeof(payload),
        "V%u,CMD,%u,%u,%u,%u",
        (unsigned)EDGEAI_PROTO_VERSION,
        (unsigned)cmd->seq,
        (unsigned)cmd->cmd,
        (unsigned)cmd->score_x1000,
        (unsigned)cmd->fault_mask);
    if (plen < 0 || (size_t)plen >= sizeof(payload)) {
        return -1;
    }
    uint8_t crc = edgeai_crc8((const uint8_t *)payload, (size_t)plen);
    int total = snprintf(out, cap, "$%s*%02X\n", payload, (unsigned)crc);
    if (total < 0 || (size_t)total >= cap) {
        return -1;
    }
    return total;
}

edgeai_parse_status_t edgeai_parse_telemetry(const char *line, edgeai_telemetry_t *out) {
    if (line == NULL || out == NULL) {
        return EDGEAI_PARSE_ERR_NULL;
    }
    char payload[EDGEAI_MAX_LINE_LEN];
    edgeai_parse_status_t st = extract_verified_payload(line, payload, sizeof(payload));
    if (st != EDGEAI_PARSE_OK) {
        return st;
    }

    char *fields[11];
    int n = split_csv_strict(payload, fields, 11);
    if (n != 10) {
        return EDGEAI_PARSE_ERR_FIELDS;
    }

    char expected_ver[8];
    snprintf(expected_ver, sizeof(expected_ver), "V%u", (unsigned)EDGEAI_PROTO_VERSION);
    if (strcmp(fields[0], expected_ver) != 0) {
        return EDGEAI_PARSE_ERR_VERSION;
    }
    if (strcmp(fields[1], "TEL") != 0) {
        return EDGEAI_PARSE_ERR_TYPE;
    }

    uint32_t seq = 0, vib = 0, motor = 0, sstate = 0, fmask = 0;
    int32_t tm = 0, ta = 0, hum = 0;

    if (!parse_strict_u32(fields[2], 0U, 65535U, &seq) ||
        !parse_strict_i32(fields[3], -4000L, 15000L, &tm) ||
        !parse_strict_i32(fields[4], -4000L, 10000L, &ta) ||
        !parse_strict_i32(fields[5], 0L, 10000L, &hum) ||
        !parse_strict_u32(fields[6], 0U, 5000U, &vib) ||
        !parse_strict_u32(fields[7], 0U, 1U, &motor) ||
        !parse_strict_u32(fields[8], 0U, 5U, &sstate) ||
        !parse_strict_u32(fields[9], 0U, 65535U, &fmask)) {
        return EDGEAI_PARSE_ERR_RANGE;
    }

    out->seq = (uint16_t)seq;
    out->t_motor_x100 = tm;
    out->t_amb_x100 = ta;
    out->hum_x100 = hum;
    out->vib_hz = (uint16_t)vib;
    out->motor_running = (uint8_t)motor;
    out->safety_state = (uint8_t)sstate;
    out->fault_mask = (uint16_t)fmask;
    return EDGEAI_PARSE_OK;
}

edgeai_parse_status_t edgeai_parse_command(const char *line, edgeai_command_t *out) {
    if (line == NULL || out == NULL) {
        return EDGEAI_PARSE_ERR_NULL;
    }
    char payload[EDGEAI_MAX_LINE_LEN];
    edgeai_parse_status_t st = extract_verified_payload(line, payload, sizeof(payload));
    if (st != EDGEAI_PARSE_OK) {
        return st;
    }

    char *fields[7];
    int n = split_csv_strict(payload, fields, 7);
    if (n != 6) {
        return EDGEAI_PARSE_ERR_FIELDS;
    }

    char expected_ver[8];
    snprintf(expected_ver, sizeof(expected_ver), "V%u", (unsigned)EDGEAI_PROTO_VERSION);
    if (strcmp(fields[0], expected_ver) != 0) {
        return EDGEAI_PARSE_ERR_VERSION;
    }
    if (strcmp(fields[1], "CMD") != 0) {
        return EDGEAI_PARSE_ERR_TYPE;
    }

    uint32_t seq = 0, cmd = 0, score = 0, fmask = 0;
    if (!parse_strict_u32(fields[2], 0U, 65535U, &seq) ||
        !parse_strict_u32(fields[3], 0U, 3U, &cmd) ||
        !parse_strict_u32(fields[4], 0U, 1000U, &score) ||
        !parse_strict_u32(fields[5], 0U, 65535U, &fmask)) {
        return EDGEAI_PARSE_ERR_RANGE;
    }

    out->seq = (uint16_t)seq;
    out->cmd = (uint8_t)cmd;
    out->score_x1000 = (uint16_t)score;
    out->fault_mask = (uint16_t)fmask;
    return EDGEAI_PARSE_OK;
}

void edgeai_seq_tracker_init(edgeai_seq_tracker_t *tracker) {
    if (tracker == NULL) {
        return;
    }
    tracker->initialized = false;
    tracker->last_seq = 0U;
    tracker->dup_count = 0U;
    tracker->gap_count = 0U;
    tracker->resync_count = 0U;
}

edgeai_seq_status_t edgeai_seq_check(edgeai_seq_tracker_t *tracker, uint16_t seq) {
    if (tracker == NULL) {
        return EDGEAI_SEQ_OK;
    }
    if (!tracker->initialized) {
        tracker->initialized = true;
        tracker->last_seq = seq;
        return EDGEAI_SEQ_OK;
    }

    if (seq == tracker->last_seq) {
        tracker->dup_count++;
        return EDGEAI_SEQ_DUPLICATE;
    }

    uint16_t delta = (uint16_t)(seq - tracker->last_seq);
    if (delta == 1U) {
        tracker->last_seq = seq;
        return EDGEAI_SEQ_OK;
    }

    /* Detect peer reboot (seq reset near 0 while last_seq was higher and not wrapping near 65535) */
    if (seq < 5U && tracker->last_seq > 10U && tracker->last_seq < 65000U) {
        tracker->last_seq = seq;
        tracker->resync_count++;
        return EDGEAI_SEQ_RESYNC;
    }

    if (delta > 1U && delta < 32768U) {
        tracker->gap_count += (uint32_t)(delta - 1U);
        tracker->last_seq = seq;
        return EDGEAI_SEQ_GAP;
    }

    /* Older out-of-order frame */
    tracker->dup_count++;
    return EDGEAI_SEQ_DUPLICATE;
}

const char *edgeai_state_name(edgeai_state_t state) {
    switch (state) {
        case EDGEAI_STATE_INIT:                return "INIT";
        case EDGEAI_STATE_NORMAL:              return "NORMAL";
        case EDGEAI_STATE_SLOW:                return "SLOW";
        case EDGEAI_STATE_STOP:                return "STOP";
        case EDGEAI_STATE_SENSOR_FAULT:        return "SENSOR_FAULT";
        case EDGEAI_STATE_COMMUNICATION_FAULT: return "COMM_FAULT";
        default:                               return "UNKNOWN";
    }
}

const char *edgeai_cmd_name(edgeai_cmd_t cmd) {
    switch (cmd) {
        case EDGEAI_CMD_NORMAL:    return "NORMAL";
        case EDGEAI_CMD_SLOW:      return "SLOW";
        case EDGEAI_CMD_STOP:      return "STOP";
        case EDGEAI_CMD_HEARTBEAT: return "HB";
        default:                   return "UNKNOWN";
    }
}

const char *edgeai_parse_status_name(edgeai_parse_status_t st) {
    switch (st) {
        case EDGEAI_PARSE_OK:               return "OK";
        case EDGEAI_PARSE_ERR_NULL:         return "ERR_NULL";
        case EDGEAI_PARSE_ERR_PREFIX:       return "ERR_PREFIX";
        case EDGEAI_PARSE_ERR_VERSION:      return "ERR_VERSION";
        case EDGEAI_PARSE_ERR_TYPE:         return "ERR_TYPE";
        case EDGEAI_PARSE_ERR_CRC_FORMAT:   return "ERR_CRC_FMT";
        case EDGEAI_PARSE_ERR_CRC_MISMATCH: return "ERR_CRC";
        case EDGEAI_PARSE_ERR_FIELDS:       return "ERR_FIELDS";
        case EDGEAI_PARSE_ERR_RANGE:        return "ERR_RANGE";
        default:                            return "ERR_UNKNOWN";
    }
}
