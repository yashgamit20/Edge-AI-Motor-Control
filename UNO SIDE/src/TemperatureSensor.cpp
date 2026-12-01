#include "TemperatureSensor.h"
#include "edgeai_config.h"

const float TemperatureSensor::MAX_DELTA_C_PER_UPDATE = 2.0f;
const float TemperatureSensor::EMA_ALPHA              = 0.25f;

TemperatureSensor::TemperatureSensor(uint8_t pin)
{
    _pin            = pin;
    _celsius        = 0.0f;
    _emaFiltered    = 0.0f;
    _valid          = false;
    _firstReading   = true;
    _lastSampleTime = 0;
}

void TemperatureSensor::begin()
{
    analogReference(INTERNAL);
    delay(5);
    for (uint8_t i = 0; i < 5; i++) {
        (void)analogRead(_pin);
    }

    float initial_c = 0.0f;
    if (_readRawCelsius(&initial_c)) {
        _emaFiltered  = initial_c;
        _celsius      = initial_c;
        _firstReading = false;
        _valid        = true;
    }
    _lastSampleTime = millis();
}

void TemperatureSensor::update()
{
    unsigned long now = millis();
    if (now - _lastSampleTime < SAMPLE_INTERVAL_MS) {
        return;
    }
    _lastSampleTime = now;

    float raw = 0.0f;
    if (!_readRawCelsius(&raw)) {
        _valid = false;
        return;
    }

    raw = _applySlewLimit(raw);
    raw = _applyEma(raw);
    _celsius = raw;
    _valid   = true;
}

bool TemperatureSensor::_readRawCelsius(float *out_c)
{
    uint32_t sum = 0;
    for (uint8_t i = 0; i < ADC_SAMPLES; i++) {
        sum += (uint32_t)analogRead(_pin);
    }
    float avgAdc = (float)sum / (float)ADC_SAMPLES;

    /* Reject open/shorted ADC rail faults (near 0V or saturated >= 1.1V Vref) */
    if (avgAdc < 2.0f || avgAdc > 1015.0f) {
        return false;
    }

    float voltage = avgAdc * (1.1f / 1024.0f);
    float temp_c  = voltage * 100.0f;
    if (temp_c < EDGEAI_TEMP_MIN_VALID_C || temp_c > EDGEAI_TEMP_MAX_VALID_C) {
        return false;
    }

    *out_c = temp_c;
    return true;
}

float TemperatureSensor::_applySlewLimit(float newValue)
{
    if (_firstReading) {
        return newValue;
    }
    float delta = newValue - _celsius;
    if (delta >  MAX_DELTA_C_PER_UPDATE) delta =  MAX_DELTA_C_PER_UPDATE;
    if (delta < -MAX_DELTA_C_PER_UPDATE) delta = -MAX_DELTA_C_PER_UPDATE;
    return _celsius + delta;
}

float TemperatureSensor::_applyEma(float newValue)
{
    if (_firstReading) {
        _emaFiltered  = newValue;
        _firstReading = false;
        return newValue;
    }
    _emaFiltered = EMA_ALPHA * newValue + (1.0f - EMA_ALPHA) * _emaFiltered;
    return _emaFiltered;
}
