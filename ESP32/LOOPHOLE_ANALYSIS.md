# Edge-AI Project: Loop Hole Analysis

This document provides a critical review of the Edge-AI stepper motor control project, identifying logical gaps, edge cases, and safety vulnerabilities across both the UNO and ESP32 codebases.

## 🔴 Critical (System Fails, Safety Risk)

### 1. Missing NaN Handling in Local Fail-Safe
- **Where:** `UnoTransmitter/src/main.cpp` - Lines 59-71 (and `computeRisk`)
- **What:** If a sensor (like the DHT11) fails, it often returns `NaN`. In C++, any comparison (e.g., `>`, `<`) with `NaN` evaluates to `false`. The `computeRisk()` function passes `NaN` straight through.
- **Impact:** If `risk` becomes `NaN`, all safety checks (`risk > 0.85f`, `> 0.6f`, etc.) fail. The logic falls through to the final `else` block, commanding the motor to run at **maximum speed** (`3000` µs interval). A sensor failure directly causes a dangerous runaway motor state.
- **Fix:** Add an explicit `if (isnan(risk))` check and default to `stepper.stop()` (or a safe slow mode) upon sensor failure.

### 2. No Watchdog / Link Loss Timeout
- **Where:** `UnoTransmitter/src/main.cpp` - Lines 120-133 (UART Command Processing)
- **What:** The UNO's `forcedMode` is exclusively updated when a command arrives from the ESP32. There is no timeout mechanism to revert to local control if communication is lost.
- **Impact:** If the ESP32 crashes, loses power, or the UART cable disconnects while the motor is in `FORCED_SLOW` or `FORCED_STOP`, the UNO will remain permanently trapped in that state, ignoring its own safety sensors.
- **Fix:** Store `lastCmdTime = millis();` upon receiving a valid command. In `loop()`, add: `if (millis() - lastCmdTime > 5000) forcedMode = FORCED_NONE;`

### 3. Stepper Coils Remain Energized on Stop
- **Where:** `UnoTransmitter/src/StepperController.cpp` - Lines 25-36 (and implied `stop()` method)
- **What:** Stopping the motor merely skips the stepping sequence (`_running = false`). The `_applyCoilState()` is not cleared.
- **Impact:** The ULN2003 driver continuously pushes maximum DC current through the last active motor coils. Over time, this will severely overheat the 28BYJ-48 stepper motor, potentially melting the casing or destroying the driver IC.
- **Fix:** Create a `deenergize()` method that writes `LOW` to all four stepper pins, and call it whenever the motor state changes to stopped.

## 🟠 High (Degrades Functionality)

### 4. Missing Hysteresis in Motor Speed Control
- **Where:** `esp32_receiver/main/main.cpp` - Lines 57-62 & `UnoTransmitter/src/main.cpp` - Lines 59-71
- **What:** Both the AI model on the ESP32 and the local `computeRisk` algorithm on the UNO flip speed states immediately upon crossing a threshold, with no debouncing or hysteresis.
- **Impact:** If sensor values or the SVM decision boundary hover right on the threshold, the system will rapidly chatter between `NORMAL` and `SLOW` every single second. This causes erratic motor behavior and mechanical stress.
- **Fix:** Implement a simple debounce counter (e.g., require 3 consecutive 'Anomaly' predictions to shift to `SLOW`, and 3 consecutive 'Normal' predictions to shift back to `NORMAL`).

## 🟡 Medium (Edge Case, Occasional Issue)

### 5. UART RX Buffer Reset Vulnerability
- **Where:** `UnoTransmitter/src/main.cpp` - Lines 113-114 (and ESP32 `main.cpp` Lines 120-121)
- **What:** If a line arrives that is longer than the buffer size, `rxLen` is reset to 0, but the code continuously reads the *remainder* of the same line into the fresh buffer.
- **Impact:** A corrupted, ultra-long string could have its tail end written to the start of the buffer. If the tail happens to match `CMD,STOP\n`, it will trigger a false command execution.
- **Fix:** If the buffer overflows, set a boolean flag `skip_to_newline = true` to actively discard all incoming characters until the next `\n` is encountered.

### 6. Ignoring `features_update` Return Value
- **Where:** `esp32_receiver/main/main.cpp` - Lines 43-45
- **What:** The code calls `features_update()` but ignores its boolean return value. 
- **Impact:** If `features_update` returns `false` (e.g., because the sample interval is too short `< MIN_DT_INTERVAL`), the code still proceeds to scale the features and execute an SVM prediction anyway. This wastes CPU cycles and generates redundant UART commands.
- **Fix:** Wrap the scaling and prediction logic inside an `if (features_update(...)) { ... }` block.

## 🟢 Low (Cosmetic, Unlikely)

### 7. AI Model Never Commands STOP
- **Where:** `esp32_receiver/main/main.cpp` - Lines 58-62
- **What:** The ESP32 AI logic maps Anomaly (`cls == 1`) to `SLOW` and Normal to `NORMAL`. It never utilizes the `STOP` command.
- **Impact:** The UNO firmware is capable of handling `FORCED_STOP`, but the ESP32 will never send it. For severe anomalies (like massive physical vibration), slowing down might not be a sufficient safety measure.
- **Fix:** Consider evaluating the distance from the SVM hyperplane. If the point is deeply anomalous, send `STOP`; if it is a mild anomaly, send `SLOW`.

---

## 📋 Summary & Recommendations

**Top 5 Priorities to Fix:**
1. Implement the `isnan()` check in the UNO's local fail-safe immediately.
2. Add a Watchdog Timeout to the UNO to detect UART disconnections.
3. Write `LOW` to all motor pins upon stopping to prevent thermal damage.
4. Add hysteresis (debouncing) to prevent motor chatter.
5. Fix the UART RX buffer overflow logic to discard trailing garbage.

**Project Triage:**
- **Must be fixed before physical deployment:** Loopholes #1, #2, and #3 are critical. Overheating motors or runaway speeds during a sensor failure pose real physical risks to the hardware.
- **Acceptable for a student project:** Loopholes #5, #6, and #7 are great talking points for a thesis or project defense, but they can be safely documented as "known limitations" without preventing the core demonstration from working.
