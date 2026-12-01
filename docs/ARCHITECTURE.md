# System Architecture

## 1. Architectural Overview
The project uses a **two-microcontroller heterogeneous edge architecture** separating hard real-time hardware interfacing (Arduino UNO / ATmega328P) from floating-point TinyML inference and optional IoT telemetry (ESP32 / Xtensa LX6 Dual-Core).

```mermaid
flowchart LR
    subgraph UNO["Arduino UNO (ATmega328P @ 16 MHz)"]
        LM35["LM35 (A0, 1.1V Vref)"] --> SENS["Sensor Drivers + Health Checks"]
        DHT["DHT11 (Pin 2)"] --> SENS
        VIB["SW-520D (Pin 4, PCINT20 ISR)"] --> SENS
        SENS --> FSM["Fail-Safe FSM + Local Risk"]
        RXU["UART RX + CRC-8 + Seq"] --> FSM
        FSM --> RAMP["Soft-Start Ramping"]
        RAMP --> TMR["Timer1 CTC ISR (Pins 8-11)"]
        TMR --> MOT["ULN2003 + 28BYJ-48 Stepper"]
        FSM --> TXU["UART TX ($V2,TEL*CRC)"]
    end

    subgraph ESP["ESP32 (FreeRTOS @ 160 MHz)"]
        RXE["uart_rx_task (Prio 6)"] -->|"s_tel_queue (depth 8)"| INF["inference_task (Prio 5)"]
        INF -->|"Feature Window (W=10)"| MLP["MLP 9->16->8->1 (float32)"]
        MLP -->|"Hysteresis"| TXE["control_tx_task (Prio 5)"]
        INF -->|"Non-blocking Queue"| IOT["iot_publish_task (Prio 2)"]
        DIAG["diag_monitor_task (Prio 2)"]
        NVS["NVS Config Store"] --> INF
    end

    TXU -->|"UART2 RX (GPIO16) @ 115200"| RXE
    TXE -->|"UART2 TX (GPIO17) -> UNO RX"| RXU
    IOT -.->|"Optional Wi-Fi + MQTT 3.1.1"| BROKER["MQTT Broker"]
```

---

## 2. Data Flow & Sequence Diagram

```mermaid
sequenceDiagram
    participant U as Arduino UNO
    participant E_RX as ESP32 uart_rx_task
    participant E_INF as ESP32 inference_task
    participant E_TX as ESP32 control_tx_task

    Note over U: INIT state: motor stopped & coils LOW until sensors valid
    loop Every 1000 ms
        U->>E_RX: $V2,TEL,seq,t_m,t_a,hum,vib,run,state,faults*CRC
        E_RX->>E_RX: Verify $V2 prefix, CRC-8, sequence
        E_RX->>E_INF: xQueueSend(g_tel_queue)
        E_INF->>E_INF: Baseline-center + 10s rolling window + MLP inference
        E_INF->>E_INF: Apply N-tick hysteresis -> NORMAL / SLOW / STOP
        E_INF->>E_TX: xQueueSend(g_cmd_queue)
        E_TX->>U: $V2,CMD,seq,cmd,score,faults*CRC
    end
    Note over U: Every 100 ms: Evaluate local limits FIRST, then remote cmd
    Note over U: If no CMD/HB for >3500 ms -> COMM_FAULT (safe SLOW + local STOP active)
```

---

## 3. FreeRTOS Task Architecture (ESP32)

| Task Name | Priority | Stack (Bytes) | Role & Synchronization |
| :--- | :---: | :---: | :--- |
| `uart_rx` | 6 | 3072 | Reads `UART_NUM_2`, frames lines via `edgeai_line_rx_t`, verifies CRC-8 & sequence, pushes to `g_tel_queue`. Registered with `esp_task_wdt`. |
| `ai_infer` | 5 | 4096 | Pops `g_tel_queue`, updates causal rolling window (`features.c`), profiles & runs `edgeai_model_predict_score()`, updates hysteresis, pushes to `g_cmd_queue` & `iot_monitor_publish()`. Registered with `esp_task_wdt`. |
| `ctrl_tx` | 5 | 3072 | Pops `g_cmd_queue` (`1000 ms` timeout), sends `$V2,CMD,...*CRC` or periodic `$V2,CMD,...,3,...*CRC` heartbeat to UNO. |
| `diag_mon` | 2 | 3072 | Logs UART errors, inference latency (`avg`/`max`), free heap, stack high-water marks, and MQTT stats every `10 s`. |
| `iot_pub` *(optional)* | 2 | 4096 | Spawned only when Wi-Fi & MQTT are enabled/configured; drains `s_pub_queue` non-blockingly over lwIP TCP sockets. |

---

## 4. Shared Modular Codebase
Both MCUs and the host C unit-test harness share [shared/edgeai_protocol/](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol):
- [edgeai_config.h](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol/include/edgeai_config.h): Single source of truth for baud rate, timeouts, hysteresis counts, physical limits, and step intervals.
- [edgeai_protocol.c](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol/src/edgeai_protocol.c): CRC-8 (`0x07`), overflow-safe line framer, strict CSV encoders/parsers, sequence tracker.
- [edgeai_safety.c](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol/src/edgeai_safety.c): 6-state fail-safe FSM and local risk computation.
