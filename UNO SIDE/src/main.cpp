#include <Arduino.h>
#include "config.h"
#include "StepperController.h"
#include "TemperatureSensor.h"
#include "DhtSensor.h"
#include "VibrationSensor.h"

StepperController stepper(STEPPER_IN1, STEPPER_IN2, STEPPER_IN3, STEPPER_IN4);
TemperatureSensor lm35(LM35_PIN);
DhtSensor         dht(DHT_PIN, DHT_TYPE);
VibrationSensor   vib(VIB_PIN);

unsigned long lastSendTime = 0;
const unsigned long SEND_INTERVAL_MS = 1000;

char    rxBuf[32];
uint8_t rxLen = 0;

enum ForcedMode { FORCED_NONE, FORCED_SLOW, FORCED_STOP };
ForcedMode forcedMode = FORCED_NONE;

uint32_t _currentInterval = 3000;
uint32_t _targetInterval  = 3000;
unsigned long _lastRampTick = 0;
const uint32_t RAMP_STEP_US = 200;
const unsigned long RAMP_PERIOD_MS = 40;

void handleUartRx();
void processCommand(const char *cmd);
float computeRisk(float t_motor, float t_amb, unsigned int vibRate);
void updateRamp();

void setup()
{
    Serial.begin(SERIAL_BAUD);

    stepper.begin();
    stepper.setStepInterval(STEPPER_SPEED_US);
    lm35.begin();
    dht.begin();
    vib.begin();

    stepper.setRunning(true);

    Serial.println(F("# UNO Ready — SW-520D + Fast Motor"));
}

void loop()
{
    stepper.update();
    lm35.update();
    dht.update();
    vib.update();

    handleUartRx();

#if ADAPTIVE_CONTROL
    float risk = computeRisk(lm35.celsius(), dht.temperatureC(), vib.rate());

    if (forcedMode == FORCED_STOP) {
        stepper.stop();
        _currentInterval = STEPPER_SPEED_US;
        _targetInterval = STEPPER_SPEED_US;
    } else if (forcedMode == FORCED_SLOW) {
        stepper.setRunning(true);
        _targetInterval = 10000;
    } else {
        if (risk > 0.85f) {
            stepper.stop();
            _currentInterval = STEPPER_SPEED_US;
            _targetInterval = STEPPER_SPEED_US;
        } else if (risk > 0.6f) {
            stepper.setRunning(true);
            _targetInterval = 10000;
        } else if (risk > 0.3f) {
            stepper.setRunning(true);
            _targetInterval = 5000;
        } else {
            stepper.setRunning(true);
            _targetInterval = STEPPER_SPEED_US;
        }
    }
#endif

    updateRamp();

    unsigned long now = millis();
    if (now - lastSendTime >= SEND_INTERVAL_MS)
    {
        lastSendTime = now;

        const char *motorStr = stepper.isRunning() ? "RUNNING" : "STOPPED";

        Serial.print(F("DATA,"));
        Serial.print(lm35.celsius(), 2);       Serial.print(',');
        Serial.print(dht.temperatureC(), 2);   Serial.print(',');
        Serial.print(dht.humidity(), 2);       Serial.print(',');
        Serial.print(vib.rate());              Serial.print(',');
        Serial.println(motorStr);
    }
}

float computeRisk(float t_motor, float t_amb, unsigned int vibRate)
{
    float dT = t_motor - t_amb;
    float tempRisk = (dT - 5.0f) / 30.0f;
    if (tempRisk < 0) tempRisk = 0;
    if (tempRisk > 1) tempRisk = 1;

    float vibRisk = ((float)vibRate - 20.0f) / 200.0f;
    if (vibRisk < 0) vibRisk = 0;
    if (vibRisk > 1) vibRisk = 1;

    return 0.6f * tempRisk + 0.4f * vibRisk;
}

void handleUartRx()
{
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n') {
            rxBuf[rxLen] = '\0';
            if (rxLen > 0) processCommand(rxBuf);
            rxLen = 0;
        } else if (c != '\r') {
            if (rxLen < sizeof(rxBuf) - 1) rxBuf[rxLen++] = c;
            else rxLen = 0;
        }
    }
}

void processCommand(const char *cmd)
{
    if (strncmp(cmd, "CMD,", 4) != 0) return;
    const char *arg = cmd + 4;

    if (strcmp(arg, "NORMAL") == 0) {
        forcedMode = FORCED_NONE;
        Serial.println(F("# CMD: NORMAL"));
    } else if (strcmp(arg, "SLOW") == 0) {
        forcedMode = FORCED_SLOW;
        Serial.println(F("# CMD: SLOW"));
    } else if (strcmp(arg, "STOP") == 0) {
        forcedMode = FORCED_STOP;
        Serial.println(F("# CMD: STOP"));
    }
}

void updateRamp()
{
    unsigned long now = millis();
    if (now - _lastRampTick >= RAMP_PERIOD_MS) {
        _lastRampTick = now;
        
        if (_currentInterval < _targetInterval) {
            if (_targetInterval - _currentInterval < RAMP_STEP_US) {
                _currentInterval = _targetInterval;
            } else {
                _currentInterval += RAMP_STEP_US;
            }
        } else if (_currentInterval > _targetInterval) {
            if (_currentInterval - _targetInterval < RAMP_STEP_US) {
                _currentInterval = _targetInterval;
            } else {
                _currentInterval -= RAMP_STEP_US;
            }
        }
        
        stepper.setStepInterval(_currentInterval);
    }
}