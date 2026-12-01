# Edge-AI Stepper Motor Control and Anomaly Detection

## 1. Executive Summary
This project implements a dual-microcontroller Edge-AI system designed to monitor, detect anomalies, and control a stepper motor in real-time. By leveraging an Arduino UNO for hardware interfacing and an ESP32 for machine learning inference, the system creates a closed-loop control mechanism that dynamically reacts to potential mechanical failures. The UNO aggregates telemetry data—including motor temperature, ambient temperature, and vibration metrics—and streams it to the ESP32 via UART. The ESP32 extracts physical features and evaluates them using a lightweight anomaly detection model trained via IsolationForest (approximated as a Z-score model for embedded execution). Based on the anomaly score, the ESP32 commands the UNO to maintain normal operation, reduce motor speed, or stop entirely to prevent damage. Although the current anomaly detection accuracy is 55%, the architecture successfully proves the viability of edge-based machine learning for predictive maintenance and closed-loop motor protection.

## 2. System Architecture
The system employs a distributed, two-node architecture consisting of a sensing/actuation node and an edge-intelligence node.

**Block Diagram Description:**
*   **Sensing & Actuation Node (Arduino UNO):** Acts as the hardware interface. It continuously reads analog and digital signals from the temperature and vibration sensors, drives the stepper motor via its driver board, and packages the sensor readings into a structured telemetry format sent over a UART serial connection. It also listens for incoming UART commands to adjust the motor state.
*   **Edge-Intelligence Node (ESP32):** Acts as the brain of the system. It receives the telemetry stream, parses the data, and computes derived features (e.g., temperature differentials and rates of change). These features are fed into an on-device anomaly detection algorithm. The output score dictates the control decision (NORMAL, SLOW, STOP), which is sent back to the UNO via UART.

## 3. Hardware Description
*   **Arduino UNO:** The primary controller for low-level hardware operations.
*   **ESP32:** A powerful microcontroller tasked with running the Edge-AI model and handling serial communications.
*   **28BYJ-48 Stepper Motor & ULN2003 Driver:** The mechanical actuator under observation. The ULN2003 receives stepping signals from the UNO.
*   **LM35 Temperature Sensor:** Affixed to the motor to measure its operating temperature.
*   **DHT11 Sensor:** Measures ambient temperature and humidity to provide environmental context.
*   **Vibration Sensor:** Detects mechanical shocks and erratic movements from the motor.
*   **Wiring Topology:** The sensors and ULN2003 are wired directly to the UNO's GPIO/Analog pins. The UNO and ESP32 are connected via a cross-wired UART link (TX to RX, RX to TX) sharing a common ground.

## 4. Software Design
The software is divided into two codebases and a Python training pipeline.

*   **UNO Modules (C++/PlatformIO):**
    *   `TemperatureSensor`, `DhtSensor`, `VibrationSensor`: Abstraction classes for reading hardware sensors.
    *   `StepperController`: Manages motor stepping sequences and speed adjustments.
    *   `main.cpp`: The main loop that reads sensors, formats telemetry strings, and parses incoming commands to adjust motor behavior.
*   **ESP32 Modules (C/ESP-IDF):**
    *   `telemetry.c`: Parses the incoming CSV-like telemetry strings.
    *   `features.c`: Maintains state across time steps to calculate derivatives (e.g., rate of change in temperature).
    *   `model.c`: Contains the auto-generated C code executing the statistical Z-score anomaly prediction.
    *   `main.c`: Orchestrates the UART communication, invokes the model, and maps scores to control commands.
*   **Training Pipeline (Python):**
    *   `train_model.py`: Parses collected log files, extracts features, trains an IsolationForest model using `scikit-learn`, and generates the static C arrays and prediction logic for `model.c`.

## 5. Feature Engineering
The model relies on four derived features instead of raw sensor values to improve generalizability:
1.  **`delta_t` (Motor Temp - Ambient Temp):** Measures the heat generated strictly by the motor, isolating it from environmental fluctuations. High values indicate overheating.
2.  **`dt_dt` (Rate of Change of `delta_t`):** Captures how rapidly the motor is heating up. A sudden spike can indicate an electrical short or mechanical stall.
3.  **`vib` (Vibration):** The raw or filtered vibration level. Correlates directly with mechanical instability or physical obstruction.
4.  **`dvib_dt` (Rate of Change of Vibration):** Identifies sudden mechanical shocks or the onset of erratic behavior, filtering out constant background vibration.

## 6. AI Model Analysis
*   **Why IsolationForest:** IsolationForest is highly effective for unsupervised anomaly detection. It works by isolating observations by randomly selecting a feature and a split value. Anomalies, being few and different, are isolated faster (shorter path lengths). This is ideal for motor data where faults are rare and unpredictable.
*   **Training Data Composition:** The dataset consists of ~4022 rows. Normal data accounts for ~2466 rows (`normal.log`, `normal_varied.log`), while fault data accounts for ~1556 rows (`fault_stall.log`, `fault_vibration.log`).
*   **Performance Interpretation:** The model achieved 55% accuracy, an anomaly F1-score of 0.27, and an anomaly recall of 26%. This means it struggles to reliably distinguish between normal noise and genuine faults.
*   **Honest Assessment of 55% Accuracy:** An accuracy of 55% is only marginally better than a random guess in a balanced dataset. The low recall (26%) is particularly concerning for a protective system, as it misses 74% of actual anomalies. This indicates that the chosen features or the unsupervised approach are insufficient to capture the complexity of the motor's fault states. The approximation of IsolationForest into a simple RMS Z-score model for the C implementation further reduces the model's non-linear decision-making capabilities.
*   **Concrete Improvement Suggestions:**
    *   Transition to a supervised learning algorithm (e.g., Random Forest or a small Neural Network) since labeled data is available.
    *   Deploy the actual IsolationForest decision path logic to the ESP32 using a library like `micromlgen` or `emlearn` instead of simplifying to Z-scores.
    *   Increase the sampling rate and extract frequency-domain features (FFT) from the vibration data.

## 7. Closed-Loop Control
The ESP32 maps the continuous anomaly score (0.0 to 1.0) to discrete states:
*   **Score > 0.80 → STOP:** Critical anomaly detected. The ESP32 sends a `CMD,STOP` signal to completely halt the motor and prevent damage.
*   **Score > 0.55 → SLOW:** Warning state. The ESP32 sends a `CMD,SLOW` signal to reduce motor speed, potentially mitigating overheating or mild vibration.
*   **Score ≤ 0.55 → NORMAL:** Safe state. The ESP32 sends `CMD,NORMAL` to allow or resume standard operation.
*   **Fail-Safe:** The system relies on constant UART communication. If the UNO stops receiving commands, it should ideally default to a safe state, though this timeout mechanism requires rigorous testing.

## 8. Results and Validation
*   **What Works:** The two-microcontroller communication pipeline is robust. Feature extraction on the ESP32 functions correctly, and the closed-loop control successfully alters the motor's state based on the model's output. The system architecture is fundamentally sound.
*   **What Doesn't:** The model's predictive power is currently inadequate for production use. The translation from an IsolationForest to a basic Z-score evaluation strips away the algorithm's strength.
*   **Demo Scenarios:**
    1.  *Normal Run:* Motor runs continuously; ESP32 logs low scores and sends `NORMAL`.
    2.  *Simulated Stall:* Forcing the motor to stop increases `dt_dt`; the score rises, eventually triggering a `SLOW` or `STOP` command.

## 9. Limitations
*   **Model Accuracy:** The 55% accuracy and 26% recall make the system unreliable as a strict safety mechanism.
*   **Algorithmic Simplification:** The C implementation uses an RMS Z-score instead of the actual IsolationForest trees, leading to a loss in model fidelity.
*   **Sensor Quality:** The LM35 and generic vibration sensors introduce significant noise, complicating feature extraction.
*   **Communication Bottleneck:** UART string parsing is relatively slow and prone to formatting errors compared to binary protocols.

## 10. Future Work
*   **Better Sensors:** Upgrade to an accelerometer (e.g., MPU6050) for high-frequency, multi-axis vibration analysis.
*   **More Faults:** Collect data for a wider variety of faults, such as voltage drops or bearing wear.
*   **Model Upgrades:** Implement a supervised classifier (like SVM or TinyML Neural Networks) and retain the full model logic on the Edge device.
*   **Cloud Integration:** Add Wi-Fi capabilities to the ESP32 to push telemetry and anomaly events to an AWS/GCP dashboard for long-term fleet monitoring.

## 11. Conclusion
This project successfully demonstrates a functional prototype for edge-based predictive maintenance. By offloading sensor management to an Arduino UNO and machine learning inference to an ESP32, the architecture achieves a clean separation of concerns. While the current model accuracy of 55% highlights the challenges of feature engineering and model deployment on constrained devices, the closed-loop control pipeline serves as a strong foundation. The project provided valuable learning outcomes in embedded communication, real-time feature extraction, and Edge-AI deployment workflows.

---

### Portfolio Additions

**Abstract**
Developed a dual-microcontroller Edge-AI system using an Arduino UNO and ESP32 to perform real-time predictive maintenance on a stepper motor. The UNO handled hardware interfacing and sensor aggregation, streaming data via UART to the ESP32. The ESP32 extracted temporal features and ran a lightweight anomaly detection algorithm to assess motor health. Based on the calculated anomaly score, the ESP32 dynamically issued closed-loop control commands back to the UNO to reduce speed or halt operations, successfully demonstrating an automated, intelligent fail-safe architecture.

**3 Bullets for a Recruiter**
*   Architected a distributed edge computing system utilizing an Arduino UNO for real-time sensor polling and an ESP32 for machine learning inference.
*   Developed a custom Python training pipeline to parse over 4,000 logs and generate a lightweight C-compatible anomaly detection model.
*   Implemented a closed-loop control mechanism that dynamically adjusts hardware actuation based on Edge-AI predictions to prevent mechanical failure.

**2 Honest Weaknesses a Reviewer Would Point Out**
*   The model achieves only a 55% accuracy and 26% recall, making it insufficiently reliable for critical protective applications without further tuning.
*   The deployment script simplifies the trained IsolationForest into a basic statistical Z-score model, resulting in a loss of the algorithm's non-linear capabilities.

**1 Sentence Summary**
An Edge-AI predictive maintenance system that uses an ESP32 to detect stepper motor anomalies and commands an Arduino UNO to dynamically adjust motor speed to prevent hardware damage.
