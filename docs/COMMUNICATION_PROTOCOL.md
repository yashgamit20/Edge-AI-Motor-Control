# UART Communication Protocol & Security Specification (Protocol V2)

## 1. Overview
The Arduino UNO and ESP32 communicate over a full-duplex **115200 baud, 8N1** asynchronous UART link using newline-delimited ASCII frames (`\n`).

Protocol V2 replaces the legacy unframed `DATA,...` / `CMD,...` strings with versioned, sequence-numbered, CRC-8 protected frames defined in a single shared C99 library ([edgeai_protocol.h](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol/include/edgeai_protocol.h) and [edgeai_protocol.c](file:///e:/Embedded%20Projects/EDGEAI/shared/edgeai_protocol/src/edgeai_protocol.c)).

---

## 2. Frame Format

Every protocol frame has the structure:
```text
$V2,<TYPE>,<FIELDS...>*<CRC8_HEX>\n
```
- **`$`**: Start-of-frame delimiter (lines beginning with `#` are optional debug comments and are ignored by parsers).
- **`V2`**: Protocol version (`EDGEAI_PROTO_VERSION = 2`). Frames with mismatched versions return `EDGEAI_PARSE_ERR_VERSION`.
- **`*<CRC8_HEX>`**: Uppercase 2-digit hexadecimal **CRC-8** (`poly = 0x07`, `init = 0x00`) computed over all bytes strictly between `$` and `*`.
- **`\n`**: End-of-frame terminator (`\r` is ignored).

### 2.1 Telemetry Frame (`UNO -> ESP32`, 1 Hz)
```text
$V2,TEL,<seq>,<t_motor_x100>,<t_amb_x100>,<hum_x100>,<vib_hz>,<motor_running>,<safety_state>,<fault_mask>*<CRC>\n
```

| Field | Type / Range | Description |
| :--- | :--- | :--- |
| `seq` | `uint16` (`0..65535`) | Monotonic TX packet sequence number |
| `t_motor_x100` | `int32` (`-4000..15000`) | LM35 motor temperature in `0.01 °C` (`-4000` = sensor invalid sentinel) |
| `t_amb_x100` | `int32` (`-4000..10000`) | DHT11 ambient temperature in `0.01 °C` (`-4000` = sensor invalid sentinel) |
| `hum_x100` | `int32` (`0..10000`) | DHT11 relative humidity in `0.01 %RH` |
| `vib_hz` | `uint16` (`0..5000`) | Vibration pulse count over the last `1000 ms` window |
| `motor_running` | `uint8` (`0 \| 1`) | `0 = STOPPED`, `1 = RUNNING` |
| `safety_state` | `uint8` (`0..5`) | UNO FSM state (`INIT`, `NORMAL`, `SLOW`, `STOP`, `SENSOR_FAULT`, `COMM_FAULT`) |
| `fault_mask` | `uint16` (`0..65535`) | Bitmask of active `edgeai_fault_bits_t` flags |

### 2.2 Command / Heartbeat Frame (`ESP32 -> UNO`, 1 Hz)
```text
$V2,CMD,<seq>,<cmd_code>,<score_x1000>,<fault_mask>*<CRC>\n
```

| Field | Type / Range | Description |
| :--- | :--- | :--- |
| `seq` | `uint16` (`0..65535`) | Monotonic TX sequence number |
| `cmd_code` | `uint8` (`0..3`) | `0 = NORMAL`, `1 = SLOW`, `2 = STOP`, `3 = HEARTBEAT` |
| `score_x1000` | `uint16` (`0..1000`) | TinyML anomaly probability scaled by `1000` |
| `fault_mask` | `uint16` (`0..65535`) | ESP32 fault/status bits (`AI_ANOMALY_WARN`, `AI_ANOMALY_CRIT`, `CRC_ERR`) |

---

## 3. Fault Bitmask (`edgeai_fault_bits_t`)
| Bit | Mask | Name | Meaning |
| :--- | :--- | :--- | :--- |
| 0 | `0x0001` | `EDGEAI_FAULT_LM35_RANGE` | LM35 ADC out of bounds (open/shorted/rail) |
| 1 | `0x0002` | `EDGEAI_FAULT_DHT_INVALID` | Consecutive DHT11 read failures |
| 2 | `0x0004` | `EDGEAI_FAULT_OVERTEMP` | Hard motor temperature or `delta_t` limit breached |
| 3 | `0x0008` | `EDGEAI_FAULT_HIGH_VIB` | Hard vibration frequency limit breached |
| 4 | `0x0010` | `EDGEAI_FAULT_COMM_TIMEOUT` | No valid ESP32 frame within `3500 ms` |
| 5 | `0x0020` | `EDGEAI_FAULT_CRC_ERR` | CRC-8 mismatch observed on UART link |
| 6 | `0x0040` | `EDGEAI_FAULT_AI_ANOMALY_WARN` | TinyML score >= `slow_thresh` (`0.50`) |
| 7 | `0x0080` | `EDGEAI_FAULT_AI_ANOMALY_CRIT` | TinyML score >= `stop_thresh` (`0.85`) |
| 8 | `0x0100` | `EDGEAI_FAULT_SENSOR_STALE` | DHT11 last valid read older than `7500 ms` |

---

## 4. Error Handling & Edge-Case Protections
1. **Overflow Tail-Injection Guard (`edgeai_line_rx_t`)**: If a burst exceeds `EDGEAI_MAX_LINE_LEN - 1` (`127` bytes) before `\n`, `overflow_discard` is latched and **all remaining bytes up to `\n` are dropped**. The tail of a corrupted long line can never be parsed as a fresh command.
2. **Strict CSV Tokenization (`split_csv_strict`)**: Unlike `strtok()`, empty fields (`,,`) are not collapsed and always trigger `EDGEAI_PARSE_ERR_FIELDS` or `EDGEAI_PARSE_ERR_RANGE`.
3. **Strict Numeric Validation**: Uses `strtol` / `strtoul` with `errno`, `end != tok`, `*end == '\0'`, and physical min/max bounds checking.
4. **Sequence Tracking (`edgeai_seq_tracker_t`)**:
   - Exact duplicates (`seq == last_seq`) are discarded (`EDGEAI_SEQ_DUPLICATE`).
   - Dropped frames (`delta > 1`) are counted in `gap_count` (`EDGEAI_SEQ_GAP`).
   - Peer reboots (`seq < 5` after `last_seq > 10`) automatically resynchronize (`EDGEAI_SEQ_RESYNC`) without locking out commands.

---

## 5. Integrity vs. Authentication (Security Model)
- **What CRC-8 provides (Data Integrity)**: CRC-8 (`0x07`) detects accidental electrical noise, UART framing glitches, single-bit flips, and truncated lines over the wired board-to-board UART link.
- **What CRC-8 does NOT provide (Cryptographic Authentication)**: CRC-8 is linear and unkeyed; an attacker with physical access to the UART trace could forge frames with valid CRCs. On a local wired PCB/breadboard link between two co-located MCUs, cryptographic HMAC/AES-GCM is unnecessary overhead, while **local safety limits on the UNO remain authoritative** even if the ESP32 sends malicious or erroneous commands.
- **Network Security (Optional MQTT)**: Credentials (`wifi_ssid`, `wifi_pass`, `mqtt_uri`) are never hardcoded; they are supplied via `menuconfig` or NVS at provisioning time. For public or untrusted networks, MQTT over TLS (`mqtts://`) should be enabled in ESP-IDF configuration.
