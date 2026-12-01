#include "StepperController.h"

const uint8_t StepperController::_sequence[StepperController::STEP_COUNT][4] = {
    {1,0,0,0}, {1,1,0,0}, {0,1,0,0}, {0,1,1,0},
    {0,0,1,0}, {0,0,1,1}, {0,0,0,1}, {1,0,0,1}
};

StepperController::StepperController(uint8_t in1, uint8_t in2, uint8_t in3, uint8_t in4)
{
    _pin[0] = in1; _pin[1] = in2; _pin[2] = in3; _pin[3] = in4;
    _stepIndex    = 0;
    _running      = true;
    _position     = 0;
    _stepInterval = 3000;   // fast
    _lastStepTime = 0;
}

void StepperController::begin()
{
    for (uint8_t i = 0; i < 4; i++) pinMode(_pin[i], OUTPUT);
    _applyCoilState(0);
    _lastStepTime = micros();
}

void StepperController::update()
{
    if (!_running) return;
    unsigned long now = micros();
    if (now - _lastStepTime >= _stepInterval) {
        _lastStepTime = now;
        _stepIndex++;
        if (_stepIndex >= STEP_COUNT) _stepIndex = 0;
        _position++;
        _applyCoilState(_stepIndex);
    }
}

void StepperController::_applyCoilState(uint8_t index)
{
    digitalWrite(_pin[0], _sequence[index][0]);
    digitalWrite(_pin[1], _sequence[index][1]);
    digitalWrite(_pin[2], _sequence[index][2]);
    digitalWrite(_pin[3], _sequence[index][3]);
}