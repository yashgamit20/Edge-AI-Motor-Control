# Safety & Fail-Safe Control Design

## 1. Core Safety Principle
**Local physical safety on the Arduino UNO always takes precedence over remote Edge-AI commands from the ESP32.**

In the baseline firmware, receiving `CMD,SLOW` caused the UNO to enter `FORCED_SLOW` and bypass the local `risk > 0.85` emergency stop check. Protocol V2 and [edgeai_safety.c](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol/src/edgeai_safety.c) eliminate this safety inversion by evaluating sensor health and hard physical limits **unconditionally before** considering remote AI commands.

---

## 2. Fail-Safe Finite State Machine (FSM)

```mermaid
stateDiagram-v2
    [*] --> INIT
    INIT --> NORMAL: Both sensors valid
    INIT --> SENSOR_FAULT: Init timeout (> 6000 ms)

    NORMAL --> SLOW: 2x (AI=SLOW or risk > 0.60)
    SLOW --> NORMAL: 5x healthy & risk < 0.25 & AI=NORMAL

    NORMAL --> STOP: Local Emergency OR 2x AI=STOP
    SLOW --> STOP: Local Emergency OR 2x AI=STOP
    COMM_FAULT --> STOP: Local Emergency

    STOP --> SLOW: 5x healthy & risk < 0.55 & AI!=STOP
    SENSOR_FAULT --> SLOW: Sensors valid x5 & risk < 0.55

    NORMAL --> COMM_FAULT: Link timeout (> 3500 ms)
    SLOW --> COMM_FAULT: Link timeout (> 3500 ms)
    COMM_FAULT --> SLOW: Link restored x5 & risk < 0.55

    NORMAL --> SENSOR_FAULT: LM35/DHT invalid or stale (> 7500 ms)
    SLOW --> SENSOR_FAULT: LM35/DHT invalid or stale (> 7500 ms)
    STOP --> SENSOR_FAULT: LM35/DHT invalid or stale (> 7500 ms)
```

### State Summary
| State | Motor Enabled | Stepper Interval | Coil State | Trigger Condition |
| :--- | :--- | :--- | :--- | :--- |
| `INIT` | `false` | De-energized | All `LOW` | Power-on until LM35 + DHT11 report valid readings (`<= 6000 ms`) |
| `NORMAL` | `true` | `3000 µs` (`5000 µs` if `risk > 0.30`) | Active half-step | Healthy sensors, valid ESP32 link, low risk |
| `SLOW` | `true` | `10000 µs` | Active half-step | Confirmed AI `SLOW`, medium local risk, or step-1 recovery |
| `STOP` | `false` | De-energized | All `LOW` | Hard thermal/vib limit, `risk >= 0.85`, or 2x AI `STOP` |
| `SENSOR_FAULT` | `false` | De-energized | All `LOW` | LM35 ADC rail fault, 2+ DHT11 failures, or DHT11 stale `> 7500 ms` |
| `COMM_FAULT` | `true` (unless emergency) | `10000 µs` (safe degraded) | Active / `LOW` on `STOP` | No valid ESP32 `CMD`/`HB` for `> 3500 ms` |

---

## 3. Hard Safety Limits & Priority Hierarchy
Evaluated every `100 ms` in [UNO SIDE/src/main.cpp](file:///e:/Embedded%20Projects/EDGEAI/UNO%20SIDE/src/main.cpp):
1. **Sensor Health Check**:
   - LM35 raw ADC average outside `[2, 1015]` (or outside `0..105 °C`) -> `SENSOR_FAULT` (motor stopped, coils de-energized).
   - DHT11 2 consecutive `NaN`/out-of-range reads or last valid reading older than `7500 ms` -> `SENSOR_FAULT`.
2. **Hard Local Emergency Limits** (cannot be overridden by `CMD,NORMAL` or `CMD,SLOW`):
   - `t_motor >= 65.0 °C` (`EDGEAI_TEMP_CRIT_C`), OR
   - `t_motor - t_amb >= 30.0 °C` (`EDGEAI_DELTA_T_CRIT_C`), OR
   - `vib_hz >= 220 Hz` (`EDGEAI_VIB_CRIT_HZ`), OR
   - `local_risk >= 0.85` (`EDGEAI_RISK_STOP_THRESH`).
3. **Link Watchdog & Timeout Recovery**:
   - UNO enables AVR hardware watchdog (`WDTO_4S`) and resets it every `loop()`.
   - ESP32 registers `uart_rx_task` and `inference_task` on `esp_task_wdt` (`5 s` timeout).
   - If ESP32 stops transmitting for `> 3500 ms`, UNO transitions to `COMMUNICATION_FAULT`, clears stale remote AI commands, and drops to `10000 µs` safe slow mode (while keeping local emergency `STOP` fully active).

---

## 4. Hysteresis, Soft-Start, and Coil De-energization
- **Hysteresis**: Escalation to `SLOW` or AI `STOP` requires `2` consecutive confirmations (`EDGEAI_HYST_ESCALATE_COUNT`); recovery requires `5` consecutive healthy evaluations (`EDGEAI_HYST_RECOVER_COUNT`) below lower deadband thresholds (`0.55` to exit `STOP`/`FAULT` into `SLOW`, `0.25` to return `SLOW -> NORMAL`).
- **Controlled Recovery**: Exiting `STOP` or `SENSOR_FAULT` always enters `SLOW` first—never directly into `3000 µs` full speed.
- **Coil De-energization**: `StepperController::stop()` disables `Timer1` compare interrupts and calls `deenergize()`, setting pins `8–11` `LOW` so ULN2003 driver channels stop dissipating static DC heat.
- **Soft-Start Ramping**: Whenever stopped, `g_currentInterval` resets to `10000 µs` (`EDGEAI_STEP_SLOW_US`), ramping smoothly toward `3000 µs` (`200 µs` every `40 ms`).
