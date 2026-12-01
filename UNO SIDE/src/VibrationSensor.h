#ifndef VIBRATION_SENSOR_H
#define VIBRATION_SENSOR_H

#include <Arduino.h>

class VibrationSensor
{
public:
    VibrationSensor(uint8_t pin);
    void begin();
    void update();
    unsigned int rate() const { return _rate; }

private:
    uint8_t       _pin;
    unsigned int  _rate;
    unsigned long _lastSecondStart;
    unsigned int  _pulseCount;
    int           _prevState;

    static const unsigned long WINDOW_MS = 1000;
};

#endif