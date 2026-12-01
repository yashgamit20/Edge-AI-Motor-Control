#include <Arduino.h>
#include <math.h>
#include "config.h"
#include "StepperController.h"
#include "TemperatureSensor.h"
#include "DhtSensor.h"
#include "VibrationSensor.h"

extern "C" {
#include "edgeai_protocol.h"
#include "edgeai_safety.h"
}

#if ENABLE_AVR_WATCHDOG && defined(__AVR__)
#include <avr/wdt.h>
#endif

StepperController stepper(STEPPER_IN1, STEPPER_IN2, STEPPER_IN3, STEPPER_IN4);
TemperatureSensor lm35(LM35_PIN);
DhtSensor         dht(DHT_PIN, DHT_TYPE);
VibrationSensor   vib(VIB_PIN);

static edgeai_safety_ctx_t   g_safety;
static edgeai_line_rx_t      g_rx;
static edgeai_seq_tracker_t  g_cmd_seq;

static unsigned long g_lastSendMs      = 0;
static unsigned long g_lastSafetyMs    = 0;
static unsigned long g_lastRampMs      = 0;
static unsigned long g_lastRemoteCmdMs = 0;

static uint16_t g_txSeq         = 0;
static bool     g_hasRemoteCmd  = false;
static uint8_t  g_remoteCmd     = EDGEAI_CMD_NORMAL;
static uint16_t g_remoteFaults  = EDGEAI_FAULT_NONE;
static uint16_t g_rxCrcErrors   = 0;

static uint32_t g_currentInterval = EDGEAI_STEP_SLOW_US;
static uint32_t g_targetInterval  = EDGEAI_STEP_SLOW_US;

static void handleUartRx(unsigned long nowMs);
static void applyMotorControl();
static void updateRamp(unsigned long nowMs);
static void sendTelemetry();

void setup()
{
#if ENABLE_AVR_WATCHDOG && defined(__AVR__)
    wdt_disable();
#endif

    Serial.begin(SERIAL_BAUD);

    stepper.begin();
    lm35.begin();
    dht.begin();
    vib.begin();

    unsigned long now = millis();
    edgeai_line_rx_init(&g_rx);
    edgeai_seq_tracker_init(&g_cmd_seq);
    edgeai_safety_init(&g_safety, (uint32_t)now);

    g_lastSendMs   = now;
    g_lastSafetyMs = now;
    g_lastRampMs   = now;

#if ENABLE_AVR_WATCHDOG && defined(__AVR__)
    wdt_enable(WDTO_4S);
#endif

#if UNO_VERBOSE_DEBUG
    Serial.println(F("# UNO Ready (V2 CRC-8 + Safety FSM + Timer1 + PCINT)"));
#endif
}

void loop()
{
#if ENABLE_AVR_WATCHDOG && defined(__AVR__)
    wdt_reset();
#endif

    unsigned long now = millis();

    stepper.update();
    lm35.update();
    dht.update();
    vib.update();

    handleUartRx(now);

#if ADAPTIVE_CONTROL
    if (now - g_lastSafetyMs >= SAFETY_EVAL_PERIOD_MS) {
        g_lastSafetyMs = now;

        edgeai_safety_input_t sin;
        sin.now_ms            = (uint32_t)now;
        sin.t_motor_c         = lm35.celsius();
        sin.t_amb_c           = dht.temperatureC();
        sin.vib_hz            = (uint16_t)vib.rate();
        sin.lm35_valid        = lm35.isValid();
        sin.dht_valid         = dht.isValid();
        sin.dht_age_ms        = (uint32_t)dht.ageMs(now);
        sin.has_remote_cmd    = g_hasRemoteCmd;
        sin.remote_cmd        = g_remoteCmd;
        sin.remote_cmd_age_ms = g_hasRemoteCmd ? (uint32_t)(now - g_lastRemoteCmdMs) : 0UL;
        sin.remote_fault_mask = (g_rxCrcErrors > 0U)
                                ? (uint16_t)(g_remoteFaults | EDGEAI_FAULT_CRC_ERR)
                                : g_remoteFaults;

        edgeai_safety_step(&g_safety, &sin);
        applyMotorControl();
    }
#endif

    updateRamp(now);

    if (now - g_lastSendMs >= EDGEAI_TELEMETRY_PERIOD_MS) {
        g_lastSendMs = now;
        sendTelemetry();
    }
}

static void handleUartRx(unsigned long nowMs)
{
    char line[EDGEAI_MAX_LINE_LEN];
    while (Serial.available() > 0) {
        char ch = (char)Serial.read();
        if (!edgeai_line_rx_push(&g_rx, ch, line, sizeof(line))) {
            continue;
        }
        /* Ignore optional debug comments */
        if (line[0] == '#') {
            continue;
        }

        edgeai_command_t cmd;
        edgeai_parse_status_t st = edgeai_parse_command(line, &cmd);
        if (st != EDGEAI_PARSE_OK) {
            if (st == EDGEAI_PARSE_ERR_CRC_MISMATCH) {
                g_rxCrcErrors++;
            }
            continue;
        }

        edgeai_seq_status_t seq_st = edgeai_seq_check(&g_cmd_seq, cmd.seq);
        if (seq_st == EDGEAI_SEQ_DUPLICATE) {
            continue;
        }

        g_hasRemoteCmd    = true;
        g_lastRemoteCmdMs = nowMs;
        g_remoteFaults    = cmd.fault_mask;
        g_rxCrcErrors     = 0U;

        if (cmd.cmd != EDGEAI_CMD_HEARTBEAT) {
            g_remoteCmd = cmd.cmd;
        }
    }
}

static void applyMotorControl()
{
    if (!g_safety.motor_enabled) {
        stepper.stop();
        /* Soft-start baseline: next start always ramps smoothly from slowest speed */
        g_currentInterval = EDGEAI_STEP_SLOW_US;
        g_targetInterval  = EDGEAI_STEP_SLOW_US;
        stepper.setStepInterval(g_currentInterval);
    } else {
        g_targetInterval = g_safety.target_step_interval_us;
        if (!stepper.isRunning()) {
            g_currentInterval = EDGEAI_STEP_SLOW_US;
            stepper.setStepInterval(g_currentInterval);
            stepper.start();
        }
    }
}

static void updateRamp(unsigned long nowMs)
{
    if (!stepper.isRunning()) {
        return;
    }
    if (nowMs - g_lastRampMs < RAMP_PERIOD_MS) {
        return;
    }
    g_lastRampMs = nowMs;

    if (g_currentInterval < g_targetInterval) {
        uint32_t diff = g_targetInterval - g_currentInterval;
        g_currentInterval = (diff < RAMP_STEP_US) ? g_targetInterval : (g_currentInterval + RAMP_STEP_US);
    } else if (g_currentInterval > g_targetInterval) {
        uint32_t diff = g_currentInterval - g_targetInterval;
        g_currentInterval = (diff < RAMP_STEP_US) ? g_targetInterval : (g_currentInterval - RAMP_STEP_US);
    }

    stepper.setStepInterval(g_currentInterval);
}

static void sendTelemetry()
{
    edgeai_telemetry_t tel;
    tel.seq           = g_txSeq++;
    tel.t_motor_x100  = lm35.isValid() ? (int32_t)lroundf(lm35.celsius() * 100.0f) : -4000L;
    tel.t_amb_x100    = dht.isValid()  ? (int32_t)lroundf(dht.temperatureC() * 100.0f) : -4000L;
    tel.hum_x100      = dht.isValid()  ? (int32_t)lroundf(dht.humidity() * 100.0f) : 0L;
    tel.vib_hz        = (uint16_t)vib.rate();
    tel.motor_running = stepper.isRunning() ? EDGEAI_MOTOR_RUNNING : EDGEAI_MOTOR_STOPPED;
    tel.safety_state  = (uint8_t)g_safety.state;
    tel.fault_mask    = g_safety.active_faults;

    char frame[EDGEAI_MAX_LINE_LEN];
    int n = edgeai_encode_telemetry(frame, sizeof(frame), &tel);
    if (n > 0) {
        Serial.write((const uint8_t *)frame, (size_t)n);
    }
}
