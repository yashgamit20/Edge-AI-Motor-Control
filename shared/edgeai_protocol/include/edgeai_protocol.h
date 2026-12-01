#ifndef EDGEAI_PROTOCOL_H
#define EDGEAI_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "edgeai_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EDGEAI_MOTOR_STOPPED = 0,
    EDGEAI_MOTOR_RUNNING = 1
} edgeai_motor_run_t;

typedef enum {
    EDGEAI_STATE_INIT = 0,
    EDGEAI_STATE_NORMAL = 1,
    EDGEAI_STATE_SLOW = 2,
    EDGEAI_STATE_STOP = 3,
    EDGEAI_STATE_SENSOR_FAULT = 4,
    EDGEAI_STATE_COMMUNICATION_FAULT = 5
} edgeai_state_t;

typedef enum {
    EDGEAI_CMD_NORMAL = 0,
    EDGEAI_CMD_SLOW = 1,
    EDGEAI_CMD_STOP = 2,
    EDGEAI_CMD_HEARTBEAT = 3
} edgeai_cmd_t;

typedef enum {
    EDGEAI_FAULT_NONE             = 0U,
    EDGEAI_FAULT_LM35_RANGE       = (1U << 0),
    EDGEAI_FAULT_DHT_INVALID      = (1U << 1),
    EDGEAI_FAULT_OVERTEMP         = (1U << 2),
    EDGEAI_FAULT_HIGH_VIB         = (1U << 3),
    EDGEAI_FAULT_COMM_TIMEOUT     = (1U << 4),
    EDGEAI_FAULT_CRC_ERR          = (1U << 5),
    EDGEAI_FAULT_AI_ANOMALY_WARN  = (1U << 6),
    EDGEAI_FAULT_AI_ANOMALY_CRIT  = (1U << 7),
    EDGEAI_FAULT_SENSOR_STALE     = (1U << 8)
} edgeai_fault_bits_t;

typedef enum {
    EDGEAI_PARSE_OK = 0,
    EDGEAI_PARSE_ERR_NULL,
    EDGEAI_PARSE_ERR_PREFIX,
    EDGEAI_PARSE_ERR_VERSION,
    EDGEAI_PARSE_ERR_TYPE,
    EDGEAI_PARSE_ERR_CRC_FORMAT,
    EDGEAI_PARSE_ERR_CRC_MISMATCH,
    EDGEAI_PARSE_ERR_FIELDS,
    EDGEAI_PARSE_ERR_RANGE
} edgeai_parse_status_t;

typedef enum {
    EDGEAI_SEQ_OK = 0,
    EDGEAI_SEQ_DUPLICATE,
    EDGEAI_SEQ_GAP,
    EDGEAI_SEQ_RESYNC
} edgeai_seq_status_t;

typedef struct {
    uint16_t seq;
    int32_t  t_motor_x100;   /* degrees C * 100 */
    int32_t  t_amb_x100;     /* degrees C * 100 */
    int32_t  hum_x100;       /* %RH * 100 */
    uint16_t vib_hz;         /* pulses/sec */
    uint8_t  motor_running;  /* edgeai_motor_run_t */
    uint8_t  safety_state;   /* edgeai_state_t */
    uint16_t fault_mask;     /* bitmask of edgeai_fault_bits_t */
} edgeai_telemetry_t;

typedef struct {
    uint16_t seq;
    uint8_t  cmd;            /* edgeai_cmd_t */
    uint16_t score_x1000;    /* 0..1000 */
    uint16_t fault_mask;     /* bitmask of edgeai_fault_bits_t */
} edgeai_command_t;

typedef struct {
    char     buf[EDGEAI_MAX_LINE_LEN];
    uint16_t len;
    bool     overflow_discard;
    uint32_t overflow_count;
} edgeai_line_rx_t;

typedef struct {
    bool     initialized;
    uint16_t last_seq;
    uint32_t dup_count;
    uint32_t gap_count;
    uint32_t resync_count;
} edgeai_seq_tracker_t;

/* CRC-8 (polynomial 0x07, init 0x00) */
uint8_t edgeai_crc8(const uint8_t *data, size_t len);

/* Overflow-safe byte-by-byte newline framer */
void edgeai_line_rx_init(edgeai_line_rx_t *rx);
bool edgeai_line_rx_push(edgeai_line_rx_t *rx, char ch, char *out_line, size_t out_cap);

/* Encoders return bytes written (excluding NUL), or -1 on error */
int edgeai_encode_telemetry(char *out, size_t cap, const edgeai_telemetry_t *tel);
int edgeai_encode_command(char *out, size_t cap, const edgeai_command_t *cmd);

/* Strict parsers validating framing, version, CRC-8, field counts, and physical ranges */
edgeai_parse_status_t edgeai_parse_telemetry(const char *line, edgeai_telemetry_t *out);
edgeai_parse_status_t edgeai_parse_command(const char *line, edgeai_command_t *out);

/* Sequence tracker */
void edgeai_seq_tracker_init(edgeai_seq_tracker_t *tracker);
edgeai_seq_status_t edgeai_seq_check(edgeai_seq_tracker_t *tracker, uint16_t seq);

/* Human-readable helpers */
const char *edgeai_state_name(edgeai_state_t state);
const char *edgeai_cmd_name(edgeai_cmd_t cmd);
const char *edgeai_parse_status_name(edgeai_parse_status_t st);

#ifdef __cplusplus
}
#endif

#endif /* EDGEAI_PROTOCOL_H */
