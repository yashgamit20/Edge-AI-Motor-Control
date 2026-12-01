#include "VibrationSensor.h"

VibrationSensor::VibrationSensor(uint8_t pin)
{
    _pin             = pin;
    _rate            = 0;
    _lastSecondStart = 0;
    _pulseCount      = 0;
    _prevState       = LOW;
}

void VibrationSensor::begin()
{
    pinMode(_pin, INPUT);
    _prevState       = digitalRead(_pin);
    _lastSecondStart = millis();
}

void VibrationSensor::update()
{
    int cur = digitalRead(_pin);
    if (cur == HIGH && _prevState == LOW) _pulseCount++;
    _prevState = cur;

    unsigned long now = millis();
    if (now - _lastSecondStart >= WINDOW_MS) {
        _rate            = _pulseCount;
        _pulseCount      = 0;
        _lastSecondStart = now;
    }
}