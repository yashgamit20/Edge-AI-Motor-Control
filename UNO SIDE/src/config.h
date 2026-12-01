#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

const unsigned long SERIAL_BAUD = 115200;

#define STEPPER_IN1 8
#define STEPPER_IN2 9
#define STEPPER_IN3 10
#define STEPPER_IN4 11

#define LM35_PIN A0
#define DHT_PIN  2
#define DHT_TYPE DHT11

#define VIB_PIN  4

#define ADAPTIVE_CONTROL 1
#define STEPPER_SPEED_US 3000   // faster motor

#endif