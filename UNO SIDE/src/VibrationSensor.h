#ifndef VIBRATION_SENSOR_H
#define VIBRATION_SENSOR_H

#include <Arduino.h>

class VibrationSensor
{
public:
    explicit VibrationSensor(uint8_t pin);
    void begin();
    void update();

    unsigned int rate() const { return _rate; }
    void onEdgeIsr();

private:
    uint8_t               _pin;
    unsigned int          _rate;
    unsigned long         _lastSecondStart;
    unsigned int          _pollPulseCount;
    int                   _prevState;
    volatile unsigned int _isrPulseCount;
    volatile uint8_t      _isrPrevHigh;
    volatile unsigned long _lastPulseUs;

    static const unsigned long WINDOW_MS = 1000;
};

#endif /* VIBRATION_SENSOR_H */
