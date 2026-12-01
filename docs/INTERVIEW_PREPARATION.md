# Technical Interview Preparation Guide

## 1. 30-Second Elevator Pitch
> "I built a dual-microcontroller Edge-AI predictive maintenance and closed-loop motor protection system using an Arduino UNO and an ESP32. The UNO handles deterministic motor stepping via `Timer1` interrupts, pin-change interrupt vibration sensing, and hard local safety interlocks, while streaming CRC-8 protected telemetry over UART. The ESP32 runs a FreeRTOS pipeline that extracts rolling-window features and executes a 305-parameter single-precision MLP in microseconds, commanding speed reductions or stops while ensuring the UNO's local fail-safe always overrides remote commands."

---

## 2. Two-Minute Technical Explanation
1. **Why Dual-MCU**: The 8-bit Arduino UNO (5V) interfaces cleanly with the 5V ULN2003 stepper driver, LM35 analog sensor, DHT11, and SW-520D vibration sensor using deterministic `Timer1` CTC and `PCINT20` interrupts. The 32-bit ESP32 (160 MHz, hardware single-precision FPU, FreeRTOS, Wi-Fi) handles feature engineering, neural network inference, and optional MQTT telemetry without starving motor step timing.
2. **Protocol & Reliability**: The two nodes exchange newline-delimited V2 frames (`$V2,TEL,...*CRC8` and `$V2,CMD,...*CRC8`) verified with CRC-8 (`0x07`), strict `strtol`/`strtoul` range validation, sequence numbers (detecting duplicates, drops, and reboots), and overflow tail-discard protection.
3. **Fail-Safe Hierarchy**: The UNO runs a 6-state FSM (`INIT`, `NORMAL`, `SLOW`, `STOP`, `SENSOR_FAULT`, `COMM_FAULT`) protected by an AVR 4-second hardware watchdog. Local thermal/vibration limits and sensor-health checks are evaluated *before* any ESP32 command, so an AI `SLOW` command can never override an emergency `STOP`. Exiting fault states uses hysteresis and steps through `SLOW` with soft-start ramping and full coil de-energization when stopped.
4. **TinyML Pipeline**: Instead of relying on `micromlgen`'s broken `OneClassSVM` export, I built a leakage-free Python pipeline with per-session causal rolling-window features and startup baseline auto-calibration (compensating for uncalibrated LM35-DHT11 offsets), benchmarked 7 models on temporal-block and cross-session splits, exported a pure-C99 `MLP(9->16->8->1)` (`1.2 KB`), and verified `100%` class parity against Python on 1,164 held-out vectors.

---

## 3. Core Engineering Decisions & Tradeoffs

| Decision | Alternative Considered | Why Chosen |
| :--- | :--- | :--- |
| **Shared C99 `edgeai_protocol` library** | Separate parsers in UNO C++ and ESP32 C | Eliminates protocol drift and lets host `gcc` unit tests verify exact firmware logic. |
| **ASCII V2 + CRC-8 vs. Binary COBS** | Binary struct framing | Human-inspectable on serial monitors (`serial_logger.py`), trivial endian-independence between 8-bit AVR and 32-bit Xtensa, while CRC-8 + strict `strtol` removes text fragility. |
| **`PCINT20` on Pin 4 + `Timer1` CTC** | Rewiring to Pin 2 (`INT0`) + `micros()` polling | Zero hardware rewiring required while eliminating DHT11-induced stepper stutter and missed pulses. |
| **Fixed-point `x100` telemetry integers** | `snprintf("%f")` floats on UNO | AVR `avr-libc` disables `%f` in `snprintf` by default; integer `x100` saves flash/RAM and avoids float formatting bugs. |
| **Custom C99 MLP exporter vs. `micromlgen`** | Patching `micromlgen` output by hand | `micromlgen` generated invalid `va_start(w, 4)` and inverted `OneClassSVM` signs; direct C99 export guarantees single-precision `expf()`, zero UB, and reproducible builds. |
| **NVS + lwIP MQTT behind Kconfig** | Hardcoded Wi-Fi credentials / blocking HTTP | Never leaks secrets, decouples network availability from local motor safety, and avoids ESP-IDF v6 external MQTT component dependency. |

---

## 4. Technical Challenges & Solutions
1. **Safety Inversion Bug**: Originally, `FORCED_SLOW` skipped the UNO's `risk > 0.85` check. *Solution*: Restructured `edgeai_safety_step()` so sensor faults and hard physical limits unconditionally precede remote commands.
2. **Stepper Coil Heating While Stopped**: `_applyCoilState(0)` energized `IN1`. *Solution*: Added `deenergize()` setting all 4 ULN2003 inputs `LOW` and disabling `Timer1` compare interrupts.
3. **Unrecoverable `micromlgen` & Data Leakage**: `OneClassSVM` had 13% recall due to uncalibrated `~3 °C` sensor offset across days, `gamma=0.001`, and scaler/test leakage. *Solution*: Baseline-centered `dt_dev`, added causal 10s rolling statistics, used purged temporal + cross-session splits, and exported `MLP(9->16->8->1)` raising temporal recall to `77.8%` (`0.780` F1).
4. **Buffer Overflow Tail Injection**: Resetting `rxLen = 0` mid-line allowed the tail of an oversized burst to execute as a command. *Solution*: Latched `overflow_discard` until `\n`.

---

## 5. 50+ Project-Specific Technical Interview Questions & Answers

### Embedded C/C++ & Arduino UNO
1. **Q: Why did `StepperController::stop()` originally overheat the motor, and how did you fix it?**
   A: `_applyCoilState(0)` applied index `0` of the step table `{1,0,0,0}`, leaving pin 8 `HIGH` and sinking steady DC current through coil 1 via ULN2003. I added `deenergize()` to drive all 4 pins `LOW` and disabled `TIMSK1`'s `OCIE1A` interrupt.
2. **Q: How does your `Timer1` CTC stepper ISR achieve sub-microsecond step timing without breaking `millis()`?**
   A: `millis()`/`micros()` use `Timer0` on ATmega328P. `Timer1` is an independent 16-bit timer configured in CTC mode (`WGM12=1`) with prescaler `8` (`0.5 µs`/tick at 16 MHz), triggering `TIMER1_COMPA_vect` cleanly regardless of `loop()` duration.
3. **Q: Why did you write directly to `PORTB` inside the `Timer1` ISR?**
   A: Pins 8–11 map to `PB0..PB3`. A read-modify-write on `PORTB` updates all 4 coils simultaneously in a few CPU cycles instead of four slow `digitalWrite()` pin-lookup calls inside an ISR.
4. **Q: Why is `volatile` necessary on `_running`, `_stepIndex`, and `_isrPulseCount`, and why isn't `volatile` alone enough for 16-bit/32-bit counters?**
   A: `volatile` prevents compiler register caching across main code and ISRs, but on 8-bit AVR reading a multi-byte variable like `long _position` or `uint16_t _isrPulseCount` takes multiple instructions and can tear if an ISR fires mid-read. I wrap those reads/resets in `noInterrupts()`/`interrupts()`.
5. **Q: How did you make vibration sensing interrupt-driven on Pin 4 without rewiring away from `INT0`/`INT1` (Pins 2/3)?**
   A: ATmega328P supports Pin Change Interrupts on every GPIO. Pin 4 (`PD4`) maps to `PCINT20` under `PCIE2`/`PCMSK2`, firing `PCINT2_vect`, where I check for a `LOW->HIGH` transition with a `200 µs` `micros()` glitch filter.
6. **Q: How do you handle `millis()` and `micros()` 32-bit rollover?**
   A: Unsigned modular subtraction `(unsigned long)(now - last) >= interval` remains exact across the `0xFFFFFFFF -> 0` wraparound as long as the elapsed interval is less than half the 32-bit range.
7. **Q: Why does `TemperatureSensor` use `analogReference(INTERNAL)` (1.1V), and what is the tradeoff?**
   A: LM35 outputs `10 mV/°C`. With a 5V reference, 1 LSB is `4.88 mV` (`~0.5 °C` quantization); with 1.1V internal reference, 1 LSB is `1.07 mV` (`~0.11 °C` resolution), at the tradeoff of saturating above `110 °C`.
8. **Q: Why do you discard initial `analogRead()` calls after `analogReference(INTERNAL)`?**
   A: Switching the ADC MUX/reference requires settling time for the internal bandgap capacitor and sample-and-hold node; discarding 5 dummy conversions prevents corrupted startup readings.
9. **Q: How do you detect a disconnected or shorted LM35?**
   A: `TemperatureSensor::_readRawCelsius()` rejects averaged ADC counts `< 2` (shorted to GND) or `> 1015` (open/rail-saturated) and sets `_valid = false`, triggering `SENSOR_FAULT`.
10. **Q: Why did the original `DhtSensor` fail silently, and how did you fix it?**
    A: It set `_valid = false` on `NaN` while leaving `_temperatureC = 0.0`, and `main.cpp` never checked `isValid()`. Now `edgeai_safety_step()` enforces `dht_valid` and checks `dht_age_ms <= 7500 ms` to catch frozen/stale sensors.
11. **Q: Why does `UNO` avoid `%f` in `snprintf()` for telemetry?**
    A: Standard `avr-libc` omits float formatting in `snprintf` to save ~1.5–2 KB of flash; encoding temperatures in fixed-point `int32_t` hundredths (`x100`) is fast, compact, and portable.
12. **Q: Why did you add `avr/wdt.h` (`WDTO_4S`), and why is `wdt_disable()` called first in `setup()`?**
    A: If an unexpected lockup halts `loop()`, the 4s watchdog resets the MCU into `INIT` (motor stopped). Calling `wdt_disable()` at the start of `setup()` prevents a boot-loop if the WDT remained active across reset.

### UART Communication, Framing & Security
13. **Q: Explain the UART RX overflow tail-injection vulnerability you fixed.**
    A: Resetting `rxLen = 0` when a buffer fills causes the remainder of the oversized line to overwrite index `0`, potentially matching a valid `$V2,CMD,...` tail. Setting `overflow_discard = true` drops all remaining bytes until `\n`.
14. **Q: Why use CRC-8 (`0x07`) instead of a simple byte-sum checksum?**
    A: A byte-sum checksum misses transposed bytes or cancelling bit errors; CRC-8 detects all single-bit, double-bit, and burst errors up to 8 bits long.
15. **Q: What is the difference between communication integrity and authentication in your system?**
    A: CRC-8 detects accidental bit corruption (integrity), not intentional spoofing by an attacker on the physical wire (authentication). Safety relies on the UNO's local hard limits never being overridable by remote UART commands.
16. **Q: Why did you replace `strtok_r` with `split_csv_strict` and `strtol` with `endptr` validation?**
    A: `strtok_r` skips consecutive commas (`,,`), shifting fields silently, and `strtof(..., NULL)` returns `0.0` on `"abc"` without error. `split_csv_strict` preserves empty fields and `strtol` checks `errno`, `end != tok`, and `*end == '\0'`.
17. **Q: How does sequence tracking distinguish packet loss from a peer microcontroller reboot?**
    A: `edgeai_seq_check()` increments `gap_count` when `delta > 1`, rejects `delta == 0` as duplicates, and detects a reboot (`EDGEAI_SEQ_RESYNC`) when `seq < 5` arrives while `last_seq > 10` (below wraparound).
18. **Q: Why is a 5V-to-3.3V level shifter / voltage divider required between UNO TX and ESP32 RX?**
    A: UNO `D1 (TX)` drives 5V CMOS, while ESP32 `GPIO16` has a ~3.6V absolute max rating. A `1 kΩ / 2 kΩ` divider drops 5V to 3.33V safely.

### Safety Engineering & State Machines
19. **Q: Walk through your 6-state fail-safe FSM.**
    A: `INIT` holds motor off until sensors validate; `NORMAL` runs fast/medium speed; `SLOW` runs at `10000 µs`; `STOP` de-energizes coils on hard limits or critical AI; `SENSOR_FAULT` halts on invalid/stale sensors; `COMMUNICATION_FAULT` drops to safe `SLOW` on link loss while keeping local `STOP` active.
20. **Q: How did you fix the `FORCED_SLOW` safety inversion bug?**
    A: `edgeai_safety_step()` checks sensor validity and hard thermal/vibration limits *before* inspecting `remote_cmd`. Thus `CMD,SLOW` or `CMD,NORMAL` can never keep the motor running above `65 °C` or `220 Hz`.
21. **Q: Explain hysteresis and controlled recovery in your controller.**
    A: Escalating to `SLOW` or AI `STOP` requires `2` consecutive detections (filtering single-sample noise), while recovering from `STOP`/`FAULT` requires `5` consecutive healthy cycles below a lower deadband (`0.55`) and always steps into `SLOW` before `NORMAL`.
22. **Q: What happens if the ESP32 crashes or the UART cable is unplugged mid-run?**
    A: After `3500 ms` without valid `CMD`/`HB` frames, UNO enters `COMMUNICATION_FAULT`, clears remote AI overrides, and runs local safety protection at degraded `SLOW` speed (or `STOP` if unsafe).
23. **Q: Why does `g_currentInterval` reset to `10000 µs` on stop?**
    A: Previously it reset to `3000 µs` (max speed), causing a sudden high-torque start when resuming `SLOW`. Resetting to `10000 µs` ensures smooth soft-start ramping.

### FreeRTOS & ESP32 Architecture
24. **Q: How did you partition tasks on the ESP32 and why?**
    A: `uart_rx` (prio 6) buffers/parses bytes promptly; `ai_infer` (prio 5) computes rolling features & MLP inference; `ctrl_tx` (prio 5) sends commands + 1 Hz heartbeats; `diag_mon` (prio 2) logs telemetry/stack health; `iot_pub` (prio 2) handles network I/O asynchronously.
25. **Q: How do FreeRTOS queues prevent inference or Wi-Fi stalls from dropping UART data?**
    A: `uart_rx` decouples byte arrival from ML/logging via `g_tel_queue`, and `iot_monitor_publish()` uses `xQueueSend(..., 0)` (zero block time) so a slow Wi-Fi socket never stalls `ai_infer` or `ctrl_tx`.
26. **Q: How do you monitor FreeRTOS task stack sizing in production/testing?**
    A: `diag_monitor_task` queries `uxTaskGetStackHighWaterMark()` for each task handle and logs minimum remaining stack words alongside `esp_get_free_heap_size()`.
27. **Q: Why are `uart_rx` and `ai_infer` registered with `esp_task_wdt_add(NULL)`?**
    A: If either critical control-path task deadlocks or spins indefinitely beyond `5 s`, the ESP32 Task Watchdog triggers recovery rather than silently hanging.
28. **Q: How are configurable thresholds stored persistently without reflashing?**
    A: `config_store.c` reads `slow_x1000`, `stop_x1000`, `hyst_esc`, `hyst_rec`, and optional Wi-Fi/MQTT settings from ESP32 NVS (`nvs_flash`) with validated bounds and compile-time fallbacks.

### TinyML & Signal Processing
29. **Q: Why did the original `OneClassSVM` fail so badly (13% recall), and what leakage existed?**
    A: `StandardScaler` was fit on all data (including faults), `OneClassSVM` trained on 100% of normal data overlapped `X_test`, random row splitting leaked 1-Hz neighbors, `gamma=0.001` underfit the RBF kernel, and `normal.log` vs `normal_varied.log` had an uncalibrated `3 °C` sensor offset.
30. **Q: How does `dt_dev` solve the cross-session `delta_t` offset problem?**
    A: Each session computes `baseline_dt` from its first 15 samples and subtracts it (`dt_dev = delta_t - baseline_dt`), removing static sensor calibration offsets while preserving thermal rise anomalies.
31. **Q: Why are your rolling-window features guaranteed to have zero future leakage?**
    A: Both `extract_session_features()` in Python and `features.c` compute statistics causally over `[i - 9 .. i]` within a single session using `ddof = 0`, verified by a pytest that mutates future rows and asserts prefix bit-identity.
32. **Q: Why did you choose `MLP(9->16->8->1)` over `DecisionTree` (which scored 0.953 temporal F1)?**
    A: `DecisionTree` severely overfit session-specific artifacts, collapsing to `0.336` F1 on cross-session folds, whereas `MLP(16,8)` achieved the highest cross-session F1 (`0.629`) alongside `0.780` temporal F1 in just `305` floats (`1.2 KB`).
33. **Q: Why did you replace `micromlgen` with a custom C99 exporter?**
    A: `micromlgen` emitted invalid `va_start(w, 4)`, wrong `OneClassSVM` sign, omitted `va_end()`, and used double-precision `pow()`/`exp()` (software-emulated on ESP32). The custom exporter emits pure single-precision `float` loops + `expf()`.
34. **Q: How do you prove the C implementation matches scikit-learn?**
    A: `test_python_vs_c_inference_equivalence` compiles `ESP32/main/model.h` with `gcc` and runs all `1,164` held-out test vectors, asserting `max(|score_c - score_py|) < 1e-4` and 100% class parity.
35. **Q: What happens on ESP32 if `t_motor` and `t_amb` arrive within `< 0.10 s`?**
    A: `features_update()` returns `false` to prevent dividing by tiny `dt` (derivative blow-up), and `inference_task` checks the return value and skips inference.
36. **Q: Why does `inference_task` skip ML updates during UNO `INIT`/`SENSOR_FAULT`?**
    A: Invalid sentinel temperatures (`-40.00 °C`) would poison the 15-sample `baseline_dt` calibration and 10-sample rolling window.

### IoT, Testing & DevOps
37. **Q: Why did you implement an lwIP MQTT 3.1.1 publisher instead of depending on `espressif/mqtt`?**
    A: In ESP-IDF v6.0.2, `mqtt` moved out of core components to the online registry. A self-contained QoS-0 lwIP socket client builds 100% offline in both ESP-IDF v5 and v6 with zero external component downloads.
38. **Q: How do you ensure Wi-Fi/MQTT outages never affect motor safety?**
    A: `iot_monitor_start()` is gated on configuration, `iot_monitor_publish()` is non-blocking (`timeout = 0`), and all safety + ML inference runs locally over UART on a completely separate set of tasks.
39. **Q: How do you avoid exposing credentials in source control?**
    A: Wi-Fi SSID/password and MQTT broker URI default to empty strings in `Kconfig.projbuild` and are loaded at runtime from NVS or user `sdkconfig` overrides (gitignored).
40. **Q: How can you test embedded firmware logic in CI without an UNO or ESP32 attached?**
    A: Pure C99 protocol, safety FSM, feature extraction, and exported model headers compile natively with `gcc -Wall -Wextra -Werror` on Linux/Windows runners, letting unit tests and closed-loop log replay run deterministically on every commit.
41. **Q: What does the closed-loop log replay harness verify?**
    A: It encodes recorded `.log` rows into `$V2,TEL` frames, passes them through `edgeai_line_rx_push` -> `edgeai_parse_telemetry` -> `features.c` -> `model.h` -> `$V2,CMD` -> `edgeai_parse_command` -> `edgeai_safety_step()`, verifying end-to-end integration.
42. **Q: What are the physical limitations of the current sensors (`SW-520D` + `DHT11`)?**
    A: `SW-520D` only counts coarse mechanical switch closures (no frequency spectrum/FFT), and `DHT11` has 1 °C granularity and a ~20 ms blocking read every 2.5 s.
43. **Q: How would you scale this to monitor 10 motors on a factory floor?**
    A: Replace point-to-point UART with RS-485/Modbus RTU or CAN bus for multi-drop wiring, upgrade vibration sensors to I2C/SPI MEMS accelerometers (FFT/RMS features), and stream anomaly events to an MQTT broker / time-series DB.
44. **Q: Why did you keep `32`-sample ADC averaging + slew limit + EMA on the LM35?**
    A: Averaging reduces white ADC noise by `sqrt(32)`, slew-rate clamping (`2.0 °C/update`) rejects single-sample EMI spikes from stepper switching, and EMA smooths thermal dynamics.
45. **Q: How does `EdgeAI` handle duplicate UART commands or telemetry?**
    A: `edgeai_seq_check()` compares incoming `seq` against `last_seq` and drops duplicates before they trigger duplicate queue messages or skewed `dt` feature updates.
46. **Q: What happens if `ai_stop_thresh` in NVS is misconfigured below `ai_slow_thresh`?**
    A: `config_store.c` clamps thresholds to valid bounds and enforces `stop_thresh > slow_thresh` (`slow_thresh + 0.15`) so `SLOW` and `STOP` bands never invert.
47. **Q: How is the UNO `HardwareSerial` TX buffer sized, and why did you disable verbose `#` echoes by default?**
    A: AVR `HardwareSerial` uses a 64-byte TX ring buffer; keeping `$V2,TEL` under ~50 bytes and setting `UNO_VERBOSE_DEBUG = 0` prevents blocking `Serial.write()` calls in `loop()`.
48. **Q: Why use `ddof = 0` in rolling standard deviation?**
    A: On a small window starting at `n = 1`, `ddof = 1` divides by zero (`n - 1 = 0`). Using `ddof = 0` in both `features.c` and Python ensures identical, division-by-zero-free edge behavior from sample 1.
49. **Q: How did you verify static code quality across the C codebase?**
    A: Host C sources compile cleanly with `gcc -std=c99 -Wall -Wextra -Werror`, UNO sources compile cleanly under PlatformIO `-Wall -Wextra`, and CI runs `cppcheck`.
50. **Q: What physical bench tests still need to be performed before deploying on hardware?**
    A: Measuring `GPIO16` voltage divider levels (`<= 3.3 V`), verifying `Timer1` step smoothness and `PCINT20` pulse accuracy with an oscilloscope/logic analyzer, testing physical DHT11/LM35 disconnect recovery, and validating WDT reset recovery.

---

## 6. Resume-Ready Description & Bullet Points

**Project Title**: Dual-MCU Edge-AI Stepper Motor Predictive Maintenance & Fail-Safe Control System

- Architected a closed-loop embedded predictive maintenance system splitting deterministic real-time actuation (`ATmega328P` / Arduino UNO) and FreeRTOS Edge-AI inference (`ESP32`) over a CRC-8 framed UART protocol (`V2`).
- Eliminated timing jitter and safety inversions by implementing `Timer1` CTC stepper control, `PCINT20` interrupt-driven vibration sensing, coil de-energization, AVR hardware watchdog (`4 s`), and a 6-state fail-safe FSM where local limits unconditionally override remote AI commands.
- Built a leakage-free TinyML pipeline with causal rolling-window feature extraction and auto-calibrated thermal baselines, exporting a single-precision C99 `MLP (9->16->8->1)` (`1.2 KB`, `84.1%` temporal accuracy / `0.780` anomaly F1 vs. `0.20` legacy) with verified Python-to-C equivalence (`< 1e-4` error) across `1,164` test vectors.
- Engineered multi-task FreeRTOS firmware with queue decoupling, NVS threshold configuration, optional non-blocking lwIP MQTT 3.1.1 telemetry, host C99 unit tests, closed-loop log replay, and GitHub Actions CI.
