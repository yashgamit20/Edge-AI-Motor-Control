#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>
#include "edgeai_config.h"

/* Serial & protocol settings */
const unsigned long SERIAL_BAUD = EDGEAI_UART_BAUD;

/* Hardware pin mapping (preserved for 100% compatibility with existing wiring) */
#define STEPPER_IN1 8
#define STEPPER_IN2 9
#define STEPPER_IN3 10
#define STEPPER_IN4 11

#define LM35_PIN    A0
#define DHT_PIN     2
#define DHT_TYPE    DHT11
#define VIB_PIN     4

/* Feature toggles */
#define ADAPTIVE_CONTROL        1
#define USE_TIMER1_STEPPER      1   /* Hardware Timer1 CTC ISR for deterministic stepping */
#define USE_PCINT_VIBRATION     1   /* Pin-change interrupt on Pin 4 (PD4/PCINT20), no rewiring */
#define USE_EXT_INT_VIBRATION   0   /* Optional: set 1 only if SW-520D is rewired to INT0/INT1 */
#define ENABLE_AVR_WATCHDOG     1
#define UNO_VERBOSE_DEBUG       0   /* Set 1 only for bench serial debugging */

/* Timing & signal conditioning */
#define STEPPER_SPEED_US        EDGEAI_STEP_FAST_US
#define VIB_GLITCH_FILTER_US    200UL
#define RAMP_STEP_US            200UL
#define RAMP_PERIOD_MS          40UL
#define SAFETY_EVAL_PERIOD_MS   100UL

#endif /* CONFIG_H */
