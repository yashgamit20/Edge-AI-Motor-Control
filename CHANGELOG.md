# Changelog

All notable engineering improvements transforming the original prototype (`baseline-original`) into an industry-oriented dual-MCU Edge-AI system.

## [2.0.0] - 2026-12-01

### Added
- **Shared C99 Core ([shared/edgeai_protocol/](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol))**:
  - Protocol V2 ASCII framing (`$V2,TEL,...*CRC8` / `$V2,CMD,...*CRC8`) with CRC-8 (`0x07`), sequence numbers, duplicate/gap/reboot detection, and overflow tail-injection protection.
  - 6-state fail-safe finite state machine (`INIT`, `NORMAL`, `SLOW`, `STOP`, `SENSOR_FAULT`, `COMMUNICATION_FAULT`) with hysteresis, controlled recovery, and unconditional local emergency override.
- **Arduino UNO Real-Time Enhancements ([UNO SIDE/](file:///e:/Embedded%20Projects/EDGEAI/UNO%20SIDE))**:
  - Hardware `Timer1` CTC ISR for deterministic stepper pulse generation (`USE_TIMER1_STEPPER = 1`).
  - Pin-change interrupt (`PCINT20` on `D4`) vibration pulse counting with `200 µs` glitch filtering (`USE_PCINT_VIBRATION = 1`, zero rewiring).
  - AVR hardware watchdog (`WDTO_4S`), `deenergize()` coil shutoff on stop, soft-start interval reset, and sensor validity/staleness checks.
- **ESP32 FreeRTOS & IoT Architecture ([ESP32/](file:///e:/Embedded%20Projects/EDGEAI/ESP32))**:
  - Decoupled FreeRTOS tasks (`uart_rx`, `ai_infer`, `ctrl_tx`, `diag_mon`) with FreeRTOS queues, `esp_task_wdt`, stack high-water mark monitoring, and microsecond latency profiling.
  - NVS runtime parameter store ([config_store.c](file:///e:/Embedded%20Projects/EDGEAI/ESP32/main/config_store.c)) and optional non-blocking lwIP Wi-Fi + MQTT 3.1.1 telemetry ([iot_monitor.c](file:///e:/Embedded%20Projects/EDGEAI/ESP32/main/iot_monitor.c)) with zero hardcoded credentials.
- **Leakage-Free TinyML Pipeline ([ml/train_and_export.py](file:///e:/Embedded%20Projects/EDGEAI/ml/train_and_export.py))**:
  - Per-session causal rolling-window features (`W = 10`) + startup `delta_t` baseline auto-calibration.
  - Deterministic pure-C99 single-precision `MLP(9->16->8->1)` exporter replacing broken `micromlgen` output.
- **Automated Testing & CI ([tests/](file:///e:/Embedded%20Projects/EDGEAI/tests), [.github/workflows/ci.yml](file:///e:/Embedded%20Projects/EDGEAI/.github/workflows/ci.yml))**:
  - Host C99 unit tests (`-Wall -Wextra -Werror`), Python `pytest` suite, 1,164-vector Python-vs-C inference parity test, and closed-loop log replay harness.
- **Documentation ([README.md](file:///e:/Embedded%20Projects/EDGEAI/README.md), `docs/`)**:
  - Full architecture, UART V2 protocol, safety design, hardware setup, ML pipeline, testing, performance, known limitations, and 50+ Q&A interview preparation guide.

### Fixed
- Fixed critical safety inversion where ESP32 `CMD,SLOW` (`FORCED_SLOW`) bypassed UNO's local `risk > 0.85` emergency stop.
- Fixed `StepperController::stop()` calling `_applyCoilState(0)` which left coil 1 (`IN1`) energized.
- Fixed UART RX buffer overflow reset tail-injection bug in both UNO and ESP32.
- Fixed `train_model.py` train/test & scaler data leakage and replaced non-compiling `model_micromlgen.h`.
- Consolidated duplicate `serial_logger.py` into [tools/serial_logger.py](file:///e:/Embedded%20Projects/EDGEAI/tools/serial_logger.py) and removed obsolete [ESP32/model_trained.c](file:///e:/Embedded%20Projects/EDGEAI/ESP32/model_trained.c).

## [0.1.0-baseline] - Original Repository State
- Preserved on Git tag `baseline-original` prior to refactoring.
