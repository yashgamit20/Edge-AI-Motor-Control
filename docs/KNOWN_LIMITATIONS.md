# Known Limitations & Validation Scope

1. **Physical Hardware Not Bench-Tested After Refactor**:
   - Both firmwares compile cleanly (`UNO` via PlatformIO, `ESP32` via ESP-IDF), and all protocol, safety FSM, feature extraction, and ML inference modules pass host C/Python tests and closed-loop log replay.
   - Physical hardware behaviors (`Timer1` ISR motor motion, `PCINT20` SW-520D pulse capture, DHT11 timing, AVR WDT reset, and live Wi-Fi/MQTT broker publishing) **require physical bench validation**.
2. **Sensor Modality Ceiling**:
   - The `SW-520D` is a mechanical ball tilt/shake switch (coarse pulse rate, no spectral frequency or amplitude resolution), and `DHT11` has `1 °C` resolution and a slow `2.5 s` polling cadence. True bearing-wear or harmonic fault detection requires upgrading to an IMU (e.g., `MPU6050`) + `SHT31`/`BME280`.
3. **Training Dataset Constraints**:
   - Existing `.log` files in [data/logs/](file:///e:/Embedded%20Projects/EDGEAI/data/logs) were captured under the legacy firmware (`M=RUN` only, uncalibrated `dT` offsets across days, limited severe thermal faults). While baseline-centering and rolling windows substantially improved recall (`13% -> 77.8%` on temporal split), cross-session generalization (`0.629` F1) reflects the small number of fault sessions (`4`).
4. **Shared UART / USB Port on Arduino UNO**:
   - `D0`/`D1` serves both USB programming/console and the ESP32 UART link. Keep `UNO_VERBOSE_DEBUG = 0` during normal operation and disconnect the ESP32 UART jumper when flashing the UNO over USB if contention occurs.
5. **UART Link Authentication**:
   - CRC-8 ensures **error detection (integrity)** against electrical noise, not cryptographic **authentication** against physical bus tampering.
6. **Not Safety-Certified**:
   - This system is an engineering/educational predictive maintenance prototype—not certified to IEC 61508 / ISO 13849 functional safety standards.
