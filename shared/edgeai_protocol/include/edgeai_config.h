#ifndef EDGEAI_CONFIG_H
#define EDGEAI_CONFIG_H

/* Protocol & framing constants */
#define EDGEAI_PROTO_VERSION          2U
#define EDGEAI_UART_BAUD              115200UL
#define EDGEAI_MAX_LINE_LEN           128U

/* Timing & watchdog constants (milliseconds) */
#define EDGEAI_TELEMETRY_PERIOD_MS    1000UL
#define EDGEAI_HEARTBEAT_PERIOD_MS    1000UL
#define EDGEAI_COMM_TIMEOUT_MS        3500UL
#define EDGEAI_INIT_TIMEOUT_MS        6000UL
#define EDGEAI_SENSOR_STALE_MS        7500UL

/* Hysteresis & controlled recovery counts */
#define EDGEAI_HYST_ESCALATE_COUNT    2U
#define EDGEAI_HYST_RECOVER_COUNT     5U

/* Physical sensor validity & hard safety thresholds */
#define EDGEAI_TEMP_MIN_VALID_C       0.0f
#define EDGEAI_TEMP_MAX_VALID_C       105.0f
#define EDGEAI_TEMP_CRIT_C            65.0f
#define EDGEAI_DELTA_T_CRIT_C         30.0f
#define EDGEAI_VIB_CRIT_HZ            220U

/* Local risk thresholds */
#define EDGEAI_RISK_STOP_THRESH       0.85f
#define EDGEAI_RISK_SLOW_THRESH       0.60f
#define EDGEAI_RISK_WARN_THRESH       0.30f
#define EDGEAI_RISK_RECOVER_SLOW      0.55f
#define EDGEAI_RISK_RECOVER_NORMAL    0.25f

/* Stepper timing intervals (microseconds per half-step) */
#define EDGEAI_STEP_FAST_US           3000UL
#define EDGEAI_STEP_MED_US            5000UL
#define EDGEAI_STEP_SLOW_US           10000UL

#endif /* EDGEAI_CONFIG_H */
