# Dual-MCU Edge-AI Stepper Motor Predictive Maintenance & Fail-Safe Control

An industry-oriented **dual-microcontroller Edge-AI predictive maintenance and closed-loop motor protection system** built on an **Arduino UNO (ATmega328P)** and an **ESP32 (FreeRTOS)**. The Arduino UNO executes deterministic real-time sensing, `Timer1` stepper actuation, and hard local safety interlocks, while the ESP32 runs causal rolling-window feature extraction, single-precision TinyML inference (`MLP 9->16->8->1`), and optional non-blocking Wi-Fi/MQTT remote monitoring over a CRC-8 framed UART protocol.

---

## Key Features

- **Fail-Safe Hierarchy & 6-State FSM**: Evaluates sensor validity (`LM35`, `DHT11`) and hard physical thermal/vibration limits *before* any remote AI command (`INIT`, `NORMAL`, `SLOW`, `STOP`, `SENSOR_FAULT`, `COMM_FAULT`). ESP32 commands can never override a local emergency stop.
- **Deterministic Real-Time UNO Firmware**:
  - Hardware `Timer1` CTC interrupt stepping (`3000 µs` fast / `5000 µs` medium / `10000 µs` slow) with soft-start ramping and full coil de-energization (`LOW` on pins `8–11`) on stop.
  - Zero-rewiring `PCINT20` pin-change interrupt vibration counting on pin `D4` (`200 µs` glitch filter).
  - AVR hardware watchdog (`4 s`), sensor health/staleness checks, and `3.5 s` UART link-loss fallback.
- **Reliable UART Protocol V2**: Shared C99 library ([shared/edgeai_protocol/](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol)) implementing `$V2,TEL`/`$V2,CMD` framing, CRC-8 (`0x07`), sequence numbers (duplicate/gap/reboot tracking), strict `strtol` range validation, and RX buffer-overflow tail-injection protection.
- **ESP32 FreeRTOS + NVS + Optional MQTT**: Multi-task pipeline (`uart_rx`, `ai_infer`, `ctrl_tx`, `diag_mon`, optional `iot_pub`) with `esp_task_wdt`, NVS runtime threshold configuration, microsecond latency profiling, stack watermark monitoring, and zero hardcoded credentials.
- **Leakage-Free TinyML Pipeline**: Per-session causal rolling-window features (`W = 10`), automatic startup thermal baseline calibration (`dt_dev`), deterministic pure-C99 single-precision exporter (`1.2 KB` model), and automated Python-vs-C equivalence testing (`< 1e-4` error across `1,164` test vectors).
- **Automated Testing & CI**: Host C99 unit tests (`-Wall -Wextra -Werror`), closed-loop log replay simulator, `pytest` suite, and GitHub Actions CI ([.github/workflows/ci.yml](file:///e:/Embedded%20Projects/EDGEAI/.github/workflows/ci.yml)).

---

## System Architecture

```mermaid
flowchart LR
    subgraph UNO["Arduino UNO (ATmega328P @ 16 MHz)"]
        S1["LM35 (A0)"] --> FSM["Fail-Safe FSM + Risk"]
        S2["DHT11 (D2)"] --> FSM
        S3["SW-520D (D4 PCINT20)"] --> FSM
        RXU["UART RX + CRC-8"] --> FSM
        FSM --> RAMP["Soft-Start Ramp"]
        RAMP --> T1["Timer1 CTC ISR (D8-D11)"]
        T1 --> MOT["ULN2003 + 28BYJ-48"]
        FSM --> TXU["UART TX ($V2,TEL*CRC)"]
    end

    subgraph ESP["ESP32 (FreeRTOS @ 160 MHz)"]
        RXE["uart_rx_task (Prio 6)"] -->|Queue| INF["inference_task (Prio 5)"]
        INF -->|Rolling W=10 + MLP| TXE["control_tx_task (Prio 5)"]
        INF -.->|Non-blocking Queue| IOT["iot_publish_task (Prio 2)"]
        DIAG["diag_monitor_task (Prio 2)"]
        NVS["NVS Config"] --> INF
    end

    TXU -->|"115200 8N1 (via 5V->3.3V divider)"| RXE
    TXE -->|"115200 8N1"| RXU
    IOT -.->|"Optional Wi-Fi + MQTT 3.1.1"| MQTT["MQTT Broker"]
```

### Data Flow Sequence

```mermaid
sequenceDiagram
    participant U as Arduino UNO
    participant R as ESP32 uart_rx
    participant I as ESP32 ai_infer
    participant T as ESP32 ctrl_tx

    U->>R: $V2,TEL,seq,t_m,t_a,hum,vib,run,state,faults*CRC
    R->>I: Validated telemetry via g_tel_queue
    I->>I: Baseline-center + 10s rolling window + MLP score
    I->>T: Hysteresis command (NORMAL / SLOW / STOP)
    T->>U: $V2,CMD,seq,cmd,score_x1000,faults*CRC
    Note over U: Local limits always evaluated before remote CMD
```

### Motor Control State Machine

```mermaid
stateDiagram-v2
    [*] --> INIT
    INIT --> NORMAL: Sensors valid
    INIT --> SENSOR_FAULT: Init > 6000 ms
    NORMAL --> SLOW: 2x AI SLOW or risk > 0.60
    SLOW --> NORMAL: 5x healthy & risk < 0.25
    NORMAL --> STOP: Local emergency or 2x AI STOP
    SLOW --> STOP: Local emergency or 2x AI STOP
    STOP --> SLOW: 5x healthy & risk < 0.55
    NORMAL --> COMM_FAULT: Link timeout > 3500 ms
    COMM_FAULT --> SLOW: Link restored 5x
    NORMAL --> SENSOR_FAULT: Sensor invalid or stale > 7500 ms
    SENSOR_FAULT --> SLOW: Sensors valid 5x
```

### FreeRTOS Task Architecture
| Task | Priority | Stack | Responsibility |
| :--- | :---: | :---: | :--- |
| `uart_rx` | 6 | 3072 B | Frames `$V2,TEL`, verifies CRC-8 & sequence, feeds `g_tel_queue` (WDT monitored) |
| `ai_infer` | 5 | 4096 B | Extracts 9 causal features, runs `MLP(9->16->8->1)`, applies hysteresis (WDT monitored) |
| `ctrl_tx` | 5 | 3072 B | Sends `$V2,CMD` and 1 Hz heartbeats over `UART_NUM_2` |
| `diag_mon` | 2 | 3072 B | Logs inference latency, UART error counters, free heap, and stack watermarks |
| `iot_pub` *(optional)* | 2 | 4096 B | Non-blocking lwIP MQTT 3.1.1 QoS-0 telemetry publisher |

---

## Hardware Requirements & Pin Mapping

| Component | UNO Pin | ESP32 Pin | Notes |
| :--- | :--- | :--- | :--- |
| `ULN2003` (`IN1..IN4`) | `D8..D11` | — | Driven `LOW` when stopped (`deenergize()`) |
| `LM35` Temperature | `A0` | — | Uses `1.1 V` internal ADC reference (`0..105 °C` valid) |
| `DHT11` Ambient | `D2` | — | Polled every `2500 ms` with staleness monitoring |
| `SW-520D` Vibration | `D4` | — | `PCINT20` rising-edge interrupt, **no rewiring needed** |
| UART Link | `D0 (RX)`, `D1 (TX)` | `GPIO17 (TX)`, `GPIO16 (RX)` | **Use 5V->3.3V divider (`1 kΩ / 2 kΩ`) on UNO TX -> GPIO16** |

Full wiring guidance: [docs/HARDWARE_SETUP.md](file:///e:/Embedded%20Projects/EDGEAI/docs/HARDWARE_SETUP.md)

---

## UART Protocol & Machine Learning Architecture

- **Protocol V2**: `$V2,TEL,<seq>,<t_motor_x100>,<t_amb_x100>,<hum_x100>,<vib_hz>,<run>,<state>,<faults>*<CRC8>\n` and `$V2,CMD,<seq>,<cmd>,<score_x1000>,<faults>*<CRC8>\n`. Full spec and integrity-vs-authentication notes: [docs/COMMUNICATION_PROTOCOL.md](file:///e:/Embedded%20Projects/EDGEAI/docs/COMMUNICATION_PROTOCOL.md).
- **TinyML Model**: `MLPClassifier(9 -> 16 -> 8 -> 1)` (`305` `float32` parameters, ~`1,220` bytes) trained in [ml/train_and_export.py](file:///e:/Embedded%20Projects/EDGEAI/ml/train_and_export.py) on 9 causal rolling-window features (`dt_dev`, `dt_dt`, `vib`, `dvib_dt`, `dt_std10`, `vib_mean10`, `vib_std10`, `vib_max10`, `dvib_abs_mean10`) and exported directly to [ESP32/main/model.h](file:///e:/Embedded%20Projects/EDGEAI/ESP32/main/model.h). Full benchmark & dataset limitations: [docs/ML_PIPELINE.md](file:///e:/Embedded%20Projects/EDGEAI/docs/ML_PIPELINE.md).

---

## Repository Structure

```text
EDGEAI/
├── .github/workflows/ci.yml        # GitHub Actions CI (tests, static checks, UNO & ESP32 builds)
├── shared/edgeai_protocol/         # Shared C99 CRC-8 protocol, framing, and 6-state safety FSM
├── UNO SIDE/                       # PlatformIO Arduino UNO firmware (Timer1, PCINT20, WDT)
├── ESP32/                          # ESP-IDF FreeRTOS firmware (AI inference, NVS, optional MQTT)
├── ml/                             # Leakage-free training, evaluation reports, and C99 exporter
├── data/logs/                      # Recorded telemetry sessions (3,869 parsed rows across 6 logs)
├── tests/                          # Host C99 unit tests, closed-loop log replay, and pytest suite
├── tools/serial_logger.py          # Auto-reconnecting serial capture script
└── docs/                           # Architecture, protocol, safety, hardware, ML, testing, interview prep
```

---

## Installation, Build, Training, and Testing

### 1. Python Setup & ML Training / Export
```bash
pip install -r requirements.txt
python ml/train_and_export.py
```

### 2. Run Automated Tests (C99 Unit Tests + Python Parity + Log Replay)
```bash
python -m pytest -v tests/python/
```

### 3. Build & Flash Arduino UNO (PlatformIO)
```bash
pio run -d "UNO SIDE"
pio run -d "UNO SIDE" -t upload
```

### 4. Build & Flash ESP32 (ESP-IDF)
```bash
# Optional: configure Wi-Fi/MQTT via `idf.py -C ESP32 menuconfig` (disabled by default)
idf.py -C ESP32 build
idf.py -C ESP32 -p COM8 flash monitor
```

### 5. Capture Serial Logs
```bash
python tools/serial_logger.py data/logs/new_session.log COM8 115200
```

---

## Verified Test Results & Performance Metrics

### Software & Build Verification Summary
| Check | Scope / Status | Measured Output |
| :--- | :--- | :--- |
| **Host Pytest + C99 Unit Tests** | **Software-Verified** (`gcc -Wall -Wextra -Werror`) | `6/6` pytest suites & `9/9` C unit tests passed |
| **Python-vs-C Inference Parity** | **Software-Verified** (`1,164` held-out vectors) | `max(|score_c - score_py|) < 1e-4`, 100% class match |
| **Closed-Loop Log Replay** | **Simulated** (`6` recorded logs, `3,869` rows) | `72.4 – 125.9 ns` host C avg inference latency |
| **Arduino UNO Build** | **Compile-Verified** (`pio run`) | Flash `14,012 B` (`43.4%`), RAM `573 B` (`28.0%`), `0` warnings |
| **ESP32 Build** | **Compile-Verified** (`idf.py build`, `-O2`) | `ESP32.bin` `790,048 B` (`25%` app free), DRAM `20.7%` used |
| **ML Held-Out Temporal Test** | **Offline Dataset** (`1,164` test rows, purged split) | Accuracy `84.11%`, Anomaly Precision `0.783`, Recall `0.778`, F1 `0.781` |
| **Physical Hardware Bench Run** | **Hardware-Dependent (Unverified)** | Pending live hardware validation checklist ([docs/TESTING.md](file:///e:/Embedded%20Projects/EDGEAI/docs/TESTING.md)) |

---

## Documentation Index

- [System Architecture](file:///e:/Embedded%20Projects/EDGEAI/docs/ARCHITECTURE.md)
- [UART Communication Protocol & Security](file:///e:/Embedded%20Projects/EDGEAI/docs/COMMUNICATION_PROTOCOL.md)
- [Safety & Fail-Safe Design](file:///e:/Embedded%20Projects/EDGEAI/docs/SAFETY_DESIGN.md)
- [Hardware Setup & Wiring](file:///e:/Embedded%20Projects/EDGEAI/docs/HARDWARE_SETUP.md)
- [ML Pipeline & Benchmarks](file:///e:/Embedded%20Projects/EDGEAI/docs/ML_PIPELINE.md)
- [Testing & Hardware Checklist](file:///e:/Embedded%20Projects/EDGEAI/docs/TESTING.md)
- [Performance & Resource Analysis](file:///e:/Embedded%20Projects/EDGEAI/docs/PERFORMANCE.md)
- [Known Limitations](file:///e:/Embedded%20Projects/EDGEAI/docs/KNOWN_LIMITATIONS.md)
- [Interview Preparation (50+ Q&A)](file:///e:/Embedded%20Projects/EDGEAI/docs/INTERVIEW_PREPARATION.md)
- [Changelog](file:///e:/Embedded%20Projects/EDGEAI/CHANGELOG.md)
