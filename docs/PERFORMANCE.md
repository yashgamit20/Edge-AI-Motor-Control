# Performance, Footprint, and Resource Analysis

All figures below are directly measured from actual compiler outputs, model export artifacts, and host benchmark runs. ESP32 on-target microsecond timing (`esp_timer_get_time()`) and FreeRTOS stack high-water marks are instrumented in [ESP32/main/main.cpp](file:///e:/Embedded%20Projects/EDGEAI/ESP32/main/main.cpp) (`DIAG` log every `10 s`) and await live hardware bench capture.

---

## 1. Firmware Binary & Memory Footprint

### Arduino UNO (`ATmega328P`, 16 MHz, 2 KB RAM, 32 KB Flash)
Measured via PlatformIO (`pio run -d "UNO SIDE"`):
- **RAM**: `573 / 2,048 bytes` (**28.0%** used, `1,475 bytes` free for stack)
- **Flash**: `14,012 / 32,256 bytes` (**43.4%** used, `18,244 bytes` free)
- **Compiler Warnings**: `0` in project and shared protocol files under `-Wall -Wextra`

### ESP32 (`Xtensa LX6`, 4 MB Flash, ESP-IDF v6.0.2, `-O2`)
Measured via `idf.py -C ESP32 size`:
- **Bootloader**: `0x65f0` (`26,096 bytes`, `9%` free)
- **Application Binary (`ESP32.bin`)**: `0xc0e20` (`790,048 bytes`, `25%` free in `1 MB` app slot)
- **Flash Code (`.text`)**: `572,424 bytes`
- **Flash Data (`.rodata` + descriptors)**: `111,776 bytes`
- **IRAM**: `88,115 / 131,072 bytes` (**67.23%** used, `42,957 bytes` free)
- **DRAM**: `37,419 / 180,736 bytes` (**20.70%** used, `143,317 bytes` free for heap & FreeRTOS task stacks)
  - `.bss`: `19,848 bytes` (`10.98%`)
  - `.data`: `17,571 bytes` (`9.72%`)
- **Total FreeRTOS Static Task Stack Allocation**:
  - `uart_rx`: `3,072 bytes`
  - `ai_infer`: `4,096 bytes`
  - `ctrl_tx`: `3,072 bytes`
  - `diag_mon`: `3,072 bytes`
  - `iot_pub` *(optional, only when MQTT enabled)*: `4,096 bytes`
  - Total: `13,312 bytes` (local UART mode) / `17,408 bytes` (with MQTT), comfortably within `143 KB` free DRAM.

---

## 2. TinyML Model Footprint & Computational Cost

| Metric | Legacy `OneClassSVM` (`micromlgen`) | Upgraded `MLP (9 -> 16 -> 8 -> 1)` |
| :--- | :--- | :--- |
| **Parameters** | `247` support vectors x 4 = `988` floats + dual coefs | `305` `float32` weights & biases |
| **Model Storage** | ~`38.6 KB` C++ header source | **`1,220 bytes`** `.rodata` |
| **Stack Buffer** | `float kernels[247]` (`988 bytes` stack) | `float x[9], h1[16], h2[8]` (**`132 bytes`** stack) |
| **Arithmetic Type** | Software-emulated `double` (`pow`, `exp`) + `va_list` | Hardware single-precision **`float32` + `expf()`** |
| **Operations / Inference** | `247` RBF kernel evaluations (`988` `pow`, `247` `exp`) | ~`280` multiply-accumulates + `24` ReLUs + `1` `expf` |
| **Measured Host Latency** | Not benchmarked (broken export) | **`72 – 126 ns`** average (`clock_gettime`) |
| **On-Target ESP32 Latency** | Unmeasured | Instrumented via `esp_timer_get_time()` *(pending bench run)* |

---

## 3. UART Link Bandwidth Utilization
At `115200` baud (`8N1`, `10` bits/byte = `11,520 bytes/s`):
- Typical `$V2,TEL,...*XX\n` frame (~`48 bytes`) once per second = `~4.2 ms` wire time (`0.42%` link utilization).
- Typical `$V2,CMD,...*XX\n` frame (~`26 bytes`) once per second = `~2.3 ms` wire time (`0.23%` link utilization).
- Total bidirectional traffic at `1 Hz` is `< 0.7%` of UART link capacity, leaving ample headroom in UNO's 64-byte TX buffer and ESP32's 2048-byte RX ring buffer.
