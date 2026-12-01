# Testing & Validation Guide

## 1. Validation Scope Classification
Because physical hardware bench testing is not currently available, every verification item is strictly classified:

| Verification Category | Method | Status |
| :--- | :--- | :--- |
| Protocol V2 encoding/decoding, CRC-8, overflow guard, sequence tracker | Host `gcc -std=c99 -Wall -Wextra -Werror` unit tests | **Software-Verified** |
| 6-state Fail-Safe FSM (`INIT`, `NORMAL`, `SLOW`, `STOP`, `SENSOR_FAULT`, `COMM_FAULT`) | Host C99 unit tests | **Software-Verified** |
| Local emergency override over AI `CMD,SLOW` / `CMD,NORMAL` | Host C99 unit tests | **Software-Verified** |
| Causal rolling-window feature extraction (`features.c` & Python) | Host C99 + `pytest` future-mutation invariance test | **Software-Verified** |
| Python `MLPClassifier` vs. exported C99 `model.h` numerical equivalence | `pytest` across all `1,164` held-out test vectors | **Software-Verified** |
| End-to-end UART V2 + features + MLP + Safety FSM closed-loop flow | Host replay simulator across all `6` recorded `.log` files (`3,869` rows) | **Simulated (Recorded Logs)** |
| Arduino UNO firmware compilation (`ATmega328P`) | PlatformIO (`pio run -d "UNO SIDE"`) | **Compile-Verified** |
| ESP32 firmware compilation (`Xtensa LX6`) | ESP-IDF (`idf.py -C ESP32 build`) | **Compile-Verified** |
| `Timer1` stepper motion, `PCINT20` pulse capture, DHT11 timing, AVR WDT reset, live UART/MQTT | Physical bench hardware | **Hardware-Dependent (Unverified)** |

---

## 2. Running Automated Tests Locally

### Run Python + C99 Unit + Parity + Replay Suite
```bash
python -m pytest -v tests/python/
```
This runs:
1. `test_parse_logs_and_nonempty_dataset`: Parses all 6 log sessions (`3,869` rows).
2. `test_causal_features_no_future_leakage`: Mutates future rows and asserts prefix features remain bit-identical.
3. `test_temporal_block_split_has_purge_gap`: Confirms chronological split with 10-sample purge gap.
4. `test_c_unit_tests_pass`: Compiles [test_edgeai.c](file:///e:/Embedded%20Projects/EDGEAI/tests/c_tests/test_edgeai.c) with `-std=c99 -Wall -Wextra -Werror` and runs all 9 C unit tests.
5. `test_python_vs_c_inference_equivalence`: Compiles [replay_and_parity.c](file:///e:/Embedded%20Projects/EDGEAI/tests/c_tests/replay_and_parity.c), runs all `1,164` test vectors, and verifies `max(|score_c - score_py|) < 1e-4` and 100% class parity.
6. `test_closed_loop_log_replay_all_sessions`: Replays all 6 recorded sessions end-to-end through protocol framing, C features, C MLP inference, and the UNO safety FSM.

### Run Closed-Loop Simulation Replay Directly
```bash
mkdir -p build
gcc -std=c99 -O2 -Wall -Wextra -Werror -I shared/edgeai_protocol/include -I ESP32/main \
  tests/c_tests/replay_and_parity.c \
  shared/edgeai_protocol/src/edgeai_protocol.c \
  shared/edgeai_protocol/src/edgeai_safety.c \
  ESP32/main/features.c -lm -o build/replay_host

./build/replay_host --replay data/logs/fault_vibration.log
```

---

## 3. Observed Host Replay Results (6 Recorded Sessions)

| Session File | Rows | `NORMAL` | `SLOW` | `STOP` | AI Warn | AI Crit | Host Avg Inference (ns) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `normal.log` | 1322 | 1041 | 191 | 90 | 116 | 60 | 73.3 ns |
| `normal_varied.log` | 1144 | 1119 | 25 | 0 | 15 | 1 | 72.4 ns |
| `fault_stall.log` | 972 | 51 | 225 | 696 | 265 | 564 | 78.5 ns |
| `fault_vibration.log` | 156 | 1 | 7 | 148 | 12 | 129 | 92.3 ns |
| `fault_heat.log` | 221 | 8 | 45 | 168 | 72 | 133 | 88.2 ns |
| `fault_cold.log` | 54 | 4 | 16 | 34 | 13 | 36 | 125.9 ns |

---

## 4. Physical Hardware Validation Checklist (Future Bench Testing)
- [ ] Verify `UNO D1 (TX) -> ESP32 GPIO16 (RX)` divider reads `<= 3.35 V` on multimeter/oscilloscope.
- [ ] Verify `UNO` enters `INIT` with pins `D8–D11` at `0 V` until LM35 + DHT11 validate, then soft-starts `10000 -> 3000 µs`.
- [ ] Verify `Timer1` stepping waveform on `D8–D11` remains steady during 2.5 s DHT11 polls.
- [ ] Trigger `SW-520D` pulses on `D4` and confirm `PCINT20` counts accurately without double-counting glitches `< 200 µs`.
- [ ] Warm LM35 past `65 °C` (or simulate `dT >= 30 °C`) while ESP32 sends `NORMAL`/`SLOW`; verify immediate `STOP` and `0 V` across all 4 coils.
- [ ] Disconnect DHT11 data wire; verify transition to `SENSOR_FAULT` within `7.5 s` and automatic recovery to `SLOW` -> `NORMAL` upon reconnection.
- [ ] Disconnect ESP32 UART wire; verify transition to `COMMUNICATION_FAULT` within `3.5 s`.
- [ ] Verify ESP32 `DIAG` logs (`inf_avg`, `hwm`, `heap`) and optional MQTT publishing over Wi-Fi.
