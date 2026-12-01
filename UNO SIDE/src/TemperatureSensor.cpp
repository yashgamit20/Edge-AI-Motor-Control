#include "TemperatureSensor.h"

const float TemperatureSensor::MAX_DELTA_C_PER_UPDATE = 2.0f;
const float TemperatureSensor::EMA_ALPHA              = 0.25f;

TemperatureSensor::TemperatureSensor(uint8_t pin)
{
    _pin            = pin;
    _celsius        = 0.0f;
    _emaFiltered    = 0.0f;
    _firstReading   = true;
    _lastSampleTime = 0;
}

void TemperatureSensor::begin()
{
    analogReference(INTERNAL);
    delay(5);
    for (uint8_t i = 0; i < 5; i++) (void)analogRead(_pin);
    _lastSampleTime = millis();
}

void TemperatureSensor::update()
{
    unsigned long now = millis();
    if (now - _lastSampleTime < SAMPLE_INTERVAL_MS) return;
    _lastSampleTime = now;

    float raw = _readRawCelsius();
    raw = _applySlewLimit(raw);
    raw = _applyEma(raw);
    _celsius = raw;
}

float TemperatureSensor::_readRawCelsius()
{
    uint32_t sum = 0;
    for (uint8_t i = 0; i < ADC_SAMPLES; i++) sum += analogRead(_pin);
    float avgAdc  = (float)sum / (float)ADC_SAMPLES;
    float voltage = avgAdc * (1.1f / 1024.0f);
    return voltage * 100.0f;
}

float TemperatureSensor::_applySlewLimit(float newValue)
{
    if (_firstReading) return newValue;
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