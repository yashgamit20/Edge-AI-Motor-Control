#include "VibrationSensor.h"
#include "config.h"

#if (USE_PCINT_VIBRATION || USE_EXT_INT_VIBRATION) && defined(__AVR__)
#include <avr/interrupt.h>
static VibrationSensor *s_vib_instance = nullptr;
#endif

#if USE_PCINT_VIBRATION && defined(__AVR__)
ISR(PCINT2_vect) {
    if (s_vib_instance != nullptr) {
        s_vib_instance->onEdgeIsr();
    }
}
#endif

#if USE_EXT_INT_VIBRATION && defined(__AVR__)
static void vib_ext_isr() {
    if (s_vib_instance != nullptr) {
        s_vib_instance->onEdgeIsr();
    }
}
#endif

VibrationSensor::VibrationSensor(uint8_t pin)
{
    _pin             = pin;
    _rate            = 0;
    _lastSecondStart = 0;
    _pollPulseCount  = 0;
    _prevState       = LOW;
    _isrPulseCount   = 0;
    _isrPrevHigh     = 0;
    _lastPulseUs     = 0;
}

void VibrationSensor::begin()
{
    pinMode(_pin, INPUT);
    _prevState       = digitalRead(_pin);
    _isrPrevHigh     = (_prevState == HIGH) ? 1U : 0U;
    _lastSecondStart = millis();

#if USE_PCINT_VIBRATION && defined(__AVR__)
    /* Pin 4 on ATmega328P is PD4 / PCINT20 (Port D -> PCIE2 / PCMSK2) */
    s_vib_instance = this;
    noInterrupts();
    PCICR  |= (1 << PCIE2);
    PCMSK2 |= (1 << PCINT20);
    interrupts();
#elif USE_EXT_INT_VIBRATION && defined(__AVR__)
    s_vib_instance = this;
    attachInterrupt(digitalPinToInterrupt(_pin), vib_ext_isr, RISING);
#endif
}

void VibrationSensor::onEdgeIsr()
{
#if USE_PCINT_VIBRATION && defined(__AVR__)
    uint8_t high = (uint8_t)((PIND & (1 << PD4)) != 0);
    uint8_t rising = (high != 0U) && (_isrPrevHigh == 0U);
    _isrPrevHigh = high;
    if (!rising) {
        return;
    }
#endif
    unsigned long nowUs = micros();
    if ((unsigned long)(nowUs - _lastPulseUs) >= VIB_GLITCH_FILTER_US) {
        _lastPulseUs = nowUs;
        if (_isrPulseCount < 65535U) {
            _isrPulseCount++;
        }
    }
}

void VibrationSensor::update()
{
#if !(USE_PCINT_VIBRATION || USE_EXT_INT_VIBRATION)
    int cur = digitalRead(_pin);
    if (cur == HIGH && _prevState == LOW) {
        _pollPulseCount++;
    }
    _prevState = cur;
#endif

    unsigned long now = millis();
    if (now - _lastSecondStart >= WINDOW_MS) {
        _lastSecondStart = now;
#if (USE_PCINT_VIBRATION || USE_EXT_INT_VIBRATION)
        noInterrupts();
        _rate = _isrPulseCount;
        _isrPulseCount = 0;
        interrupts();
#else
        _rate = _pollPulseCount;
        _pollPulseCount = 0;
#endif
    }
}
