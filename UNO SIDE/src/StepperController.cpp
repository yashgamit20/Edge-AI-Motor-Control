#include "StepperController.h"
#include "config.h"

#if USE_TIMER1_STEPPER && defined(__AVR__)
#include <avr/interrupt.h>
static StepperController *s_timer1_instance = nullptr;

ISR(TIMER1_COMPA_vect) {
    if (s_timer1_instance != nullptr) {
        s_timer1_instance->onTimerIsr();
    }
}
#endif

const uint8_t StepperController::_sequence[StepperController::STEP_COUNT][4] = {
    {1,0,0,0}, {1,1,0,0}, {0,1,0,0}, {0,1,1,0},
    {0,0,1,0}, {0,0,1,1}, {0,0,0,1}, {1,0,0,1}
};

StepperController::StepperController(uint8_t in1, uint8_t in2, uint8_t in3, uint8_t in4)
{
    _pin[0] = in1; _pin[1] = in2; _pin[2] = in3; _pin[3] = in4;
    _stepIndex    = 0;
    _running      = false; /* Safe default: stopped until INIT checks pass */
    _position     = 0;
    _stepInterval = EDGEAI_STEP_SLOW_US;
    _lastStepTime = 0;
}

void StepperController::begin()
{
    for (uint8_t i = 0; i < 4; i++) {
        pinMode(_pin[i], OUTPUT);
    }
    deenergize();
    _lastStepTime = micros();

#if USE_TIMER1_STEPPER && defined(__AVR__)
    s_timer1_instance = this;
    noInterrupts();
    TCCR1A = 0;
    TCCR1B = 0;
    TCNT1  = 0;
    /* CTC mode (WGM12=1), prescaler 8 (CS11=1) -> 0.5 us per tick at 16 MHz */
    TCCR1B = (1 << WGM12) | (1 << CS11);
    TIMSK1 &= ~(1 << OCIE1A);
    interrupts();
    _configureTimer1(_stepInterval);
#endif
}

void StepperController::setRunning(bool state)
{
    if (state) {
        start();
    } else {
        stop();
    }
}

void StepperController::start()
{
    if (_running) {
        return;
    }
    _lastStepTime = micros();
    noInterrupts();
    _running = true;
#if USE_TIMER1_STEPPER && defined(__AVR__)
    TCNT1 = 0;
    TIMSK1 |= (1 << OCIE1A);
#endif
    interrupts();
}

void StepperController::stop()
{
    noInterrupts();
    _running = false;
#if USE_TIMER1_STEPPER && defined(__AVR__)
    TIMSK1 &= ~(1 << OCIE1A);
#endif
    interrupts();
    deenergize();
}

void StepperController::deenergize()
{
    for (uint8_t i = 0; i < 4; i++) {
        digitalWrite(_pin[i], LOW);
    }
}

long StepperController::position() const
{
    noInterrupts();
    long pos = _position;
    interrupts();
    return pos;
}

void StepperController::resetPosition()
{
    noInterrupts();
    _position = 0;
    interrupts();
}

void StepperController::setStepInterval(unsigned long us)
{
    if (us < 1000UL) {
        us = 1000UL;
    }
    if (us > 32000UL) {
        us = 32000UL;
    }
    if (us == _stepInterval) {
        return;
    }
    _stepInterval = us;
    _configureTimer1(us);
}

void StepperController::_configureTimer1(unsigned long us)
{
#if USE_TIMER1_STEPPER && defined(__AVR__)
    /* 16 MHz / 8 = 2 ticks per microsecond */
    uint32_t ticks = (us * 2UL);
    if (ticks > 1UL) {
        ticks -= 1UL;
    }
    if (ticks > 65535UL) {
        ticks = 65535UL;
    }
    noInterrupts();
    OCR1A = (uint16_t)ticks;
    if (TCNT1 >= OCR1A) {
        TCNT1 = 0;
    }
    interrupts();
#else
    (void)us;
#endif
}

void StepperController::onTimerIsr()
{
    if (!_running) {
        return;
    }
    uint8_t idx = _stepIndex + 1U;
    if (idx >= STEP_COUNT) {
        idx = 0U;
    }
    _stepIndex = idx;
    _position++;

    /* Fast direct PORTB write when using default pins 8..11 (PB0..PB3) */
    if (_pin[0] == 8 && _pin[1] == 9 && _pin[2] == 10 && _pin[3] == 11) {
        uint8_t mask = (uint8_t)((_sequence[idx][0] << 0) |
                                 (_sequence[idx][1] << 1) |
                                 (_sequence[idx][2] << 2) |
                                 (_sequence[idx][3] << 3));
        PORTB = (uint8_t)((PORTB & 0xF0U) | mask);
    } else {
        _applyCoilState(idx);
    }
}

void StepperController::update()
{
#if USE_TIMER1_STEPPER && defined(__AVR__)
    /* Stepping is handled deterministically by Timer1 ISR */
    return;
#else
    if (!_running) {
        return;
    }
    unsigned long now = micros();
    if (now - _lastStepTime >= _stepInterval) {
        _lastStepTime = now;
        _stepIndex++;
        if (_stepIndex >= STEP_COUNT) {
            _stepIndex = 0;
        }
        _position++;
        _applyCoilState(_stepIndex);
    }
#endif
}

void StepperController::_applyCoilState(uint8_t index)
{
    digitalWrite(_pin[0], _sequence[index][0]);
    digitalWrite(_pin[1], _sequence[index][1]);
    digitalWrite(_pin[2], _sequence[index][2]);
    digitalWrite(_pin[3], _sequence[index][3]);
}
