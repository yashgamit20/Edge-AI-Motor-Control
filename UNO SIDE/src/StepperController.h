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
    void setRunning(bool state);
    void start();
    void stop();
    void deenergize();

    long position() const;
    void resetPosition();

    unsigned long stepInterval() const { return _stepInterval; }
    void setStepInterval(unsigned long us);

    /* Called by Timer1 ISR when USE_TIMER1_STEPPER == 1 */
    void onTimerIsr();

private:
    uint8_t _pin[4];
    static const uint8_t STEP_COUNT = 8;
    static const uint8_t _sequence[STEP_COUNT][4];

    volatile uint8_t _stepIndex;
    volatile bool    _running;
    volatile long    _position;
    unsigned long    _stepInterval;
    unsigned long    _lastStepTime;

    void _applyCoilState(uint8_t index);
    void _configureTimer1(unsigned long us);
};

#endif /* STEPPER_CONTROLLER_H */
