#ifndef TEMPERATURE_SENSOR_H
#define TEMPERATURE_SENSOR_H

#include <Arduino.h>

class TemperatureSensor
{
public:
    TemperatureSensor(uint8_t pin);
    void begin();
    void update();
    float celsius() const { return _celsius; }

private:
    uint8_t       _pin;
    float         _celsius;
    unsigned long _lastSampleTime;

    static const uint8_t  ADC_SAMPLES        = 32;
    static const uint16_t SAMPLE_INTERVAL_MS = 250;
    static const float    MAX_DELTA_C_PER_UPDATE;
    static const float    EMA_ALPHA;

    float _emaFiltered;
    bool  _firstReading;

    float _readRawCelsius();
    float _applySlewLimit(float newValue);
    float _applyEma(float newValue);
};

#endif