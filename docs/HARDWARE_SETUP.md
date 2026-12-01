# Hardware Setup & Wiring Guide

## 1. Bill of Materials (BOM)
- **Arduino UNO (ATmega328P)**: Real-time sensor polling, safety FSM, and stepper actuation.
- **ESP32 DevKit (ESP32-WROOM / 4 MB Flash)**: Edge-AI inference, FreeRTOS UART handling, optional Wi-Fi/MQTT.
- **28BYJ-48 Stepper Motor + ULN2003 Driver Board**: 5V unipolar 4-phase stepper motor.
- **LM35 Analog Temperature Sensor**: Mounted on/near stepper motor housing.
- **DHT11 Digital Temp/Humidity Sensor**: Ambient environment reference.
- **SW-520D Vibration Sensor Module**: Mechanical shock/vibration digital pulse sensor.
- **5V-to-3.3V Level Shifter (or `1 kΩ` / `2 kΩ` resistor divider)**: Protects ESP32 3.3V RX (`GPIO16`) from UNO 5V TX (`Pin 1`).

---

## 2. Pin Mapping (Preserved 100% Compatible with Existing Hardware)

### Arduino UNO Pins
| Signal | UNO Pin | Hardware Peripheral | Notes |
| :--- | :--- | :--- | :--- |
| Stepper `IN1..IN4` | `D8, D9, D10, D11` | `PORTB` (`PB0..PB3`) / `Timer1` ISR | Half-step 8-phase sequence; driven `LOW` when stopped |
| LM35 `Vout` | `A0` | 10-bit ADC (`INTERNAL` 1.1 V ref) | Max `110 °C` (`10 mV/°C`), 32x averaged |
| DHT11 `DATA` | `D2` | Digital I/O | Polled every `2500 ms` (requires 10 kΩ pull-up if bare sensor) |
| SW-520D `DO` | `D4` | `PCINT20` (`PD4`, `PCIE2`) | Interrupt-driven rising-edge counter (`200 µs` glitch filter), **no rewiring needed** |
| UART `RX` / `TX` | `D0` / `D1` | Hardware `USART0` (`115200 8N1`) | Shared with USB-Serial; disconnect ESP32 link if `avrdude` upload conflicts |

### ESP32 Pins
| Signal | ESP32 Pin | Peripheral | Notes |
| :--- | :--- | :--- | :--- |
| `UART2 TX` | `GPIO17` | `UART_NUM_2` | Connects to UNO `D0 (RX)` (3.3 V logic exceeds UNO `VIH` threshold of ~3.0 V) |
| `UART2 RX` | `GPIO16` | `UART_NUM_2` | Connects to UNO `D1 (TX)` **via level shifter or `1 kΩ / 2 kΩ` voltage divider** |
| `GND` | `GND` | Common Ground | Must tie UNO `GND`, ESP32 `GND`, and ULN2003 `GND` together |

---

## 3. Critical Electrical Safety Notes
1. **Logic Level Shifting on UNO TX -> ESP32 RX**: Espressif datasheets specify ESP32 GPIOs are **3.3 V** and **not 5 V tolerant**. Always place a bidirectional level shifter or a `1 kΩ` (series from UNO TX) + `2 kΩ` (to GND) resistor divider (`5 V * 2 / 3 = 3.33 V`) before `GPIO16`.
2. **Motor Power Supply**: Power the ULN2003 + 28BYJ-48 from an external regulated 5 V supply sharing common ground with the UNO, rather than drawing peak coil currents through the UNO USB polyfuse or onboard regulator.
3. **Optional External Interrupt Rewiring**: If you later rewire SW-520D from `D4` to `D3` (`INT1`) or swap `D2`/`D4`, set `#define USE_PCINT_VIBRATION 0` and `#define USE_EXT_INT_VIBRATION 1` in [UNO SIDE/src/config.h](file:///e:/Embedded%20Projects/EDGEAI/UNO%20SIDE/src/config.h). Default firmware uses `PCINT20` on `D4` with **zero rewiring**.
