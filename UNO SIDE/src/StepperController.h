#ifndef STEPPER_CONTROLLER_H
#define STEPPER_CONTROLLER_H

#include <Arduino.h>

class StepperController
{
public:
    StepperController(uint8_t in1, uint8_t in2, uint8_t in3, uint8_t in4);
    void begin();
    void update();

    bool isRunning() const { return _running; }
    void setRunning(bool state) { _running = state; }
    void start() { _running = true; }
    void stop() { _running = false; _applyCoilState(0); }

    long position() const { return _position; }
    void resetPosition() { _position = 0; }

    unsigned long stepInterval() const { return _stepInterval; }
    void setStepInterval(unsigned long us) { _stepInterval = us; }

private:
    uint8_t _pin[4];
    static const uint8_t STEP_COUNT = 8;
    static const uint8_t _sequence[STEP_COUNT][4];

    uint8_t       _stepIndex;
    bool          _running;
    long          _position;
    unsigned long _stepInterval;
    unsigned long _lastStepTime;

    void _applyCoilState(uint8_t index);
};

#endif