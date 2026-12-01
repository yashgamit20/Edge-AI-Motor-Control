# Machine Learning Pipeline & TinyML Deployment

## 1. What Was Fixed from the Original Pipeline
1. **Eliminated Data Leakage**:
   - Previously, `StandardScaler` was fit on all rows (including faults), `OneClassSVM` was fit on 100% of normal rows and evaluated on a random 25% split of those same rows, and consecutive 1-Hz time-series points leaked across train/test.
   - [train_and_export.py](file:///e:/Embedded%20Projects/EDGEAI/ml/train_and_export.py) splits sessions **chronologically with a 10-sample purge gap** (`temporal_block_split`) AND evaluates **2-fold cross-session generalization** (`normal_session_1 + stall + heat` vs. `normal_session_2 + vibration + cold`), fitting `StandardScaler` strictly on training rows.
2. **Solved Inter-Session Sensor Offset**:
   - Raw logs showed a static `~3 °C` baseline shift between sessions (`normal.log` mean `delta_t = -2.09 °C` vs. `normal_varied.log` mean `delta_t = +0.97 °C`) due to uncalibrated LM35-vs-DHT11 offset.
   - Both [features.c](file:///e:/Embedded%20Projects/EDGEAI/ESP32/main/features.c) and [train_and_export.py](file:///e:/Embedded%20Projects/EDGEAI/ml/train_and_export.py) compute `dt_dev = delta_t - baseline_dt`, auto-calibrating `baseline_dt` from the first `15` valid samples of each session.
3. **Added Causal Rolling-Window Statistical Features (`W = 10`, `ddof = 0`)**:
   - `dt_dev`: Baseline-centered temperature differential (`°C`)
   - `dt_dt`: EMA-smoothed motor thermal slew rate (`d(t_motor)/dt`, `°C/s`)
   - `vib`: Current vibration rate (`Hz`)
   - `dvib_dt`: EMA-smoothed vibration slew rate (`Hz/s`)
   - `dt_std10`: 10-sample rolling standard deviation of `delta_t`
   - `vib_mean10`: 10-sample rolling mean of `vib`
   - `vib_std10`: 10-sample rolling standard deviation of `vib`
   - `vib_max10`: 10-sample rolling maximum of `vib`
   - `dvib_abs_mean10`: 10-sample rolling mean of `|dvib_dt|`
4. **Replaced Broken `micromlgen` Export**:
   - `micromlgen.port()` previously produced invalid `va_start(w, 4)` and inverted decision signs (`- (` instead of `+ (`), requiring manual edits and omitting `va_end()`.
   - Now `export_mlp_to_c_header()` deterministically writes pure single-precision C99 (`float` + `expf()`) directly to [ESP32/main/model.h](file:///e:/Embedded%20Projects/EDGEAI/ESP32/main/model.h).

---

## 2. Dataset Composition & Honest Limitations
Source logs in [data/logs/](file:///e:/Embedded%20Projects/EDGEAI/data/logs) (`3,869` parsed rows across `6` sessions):
- `normal.log` (`1,322` rows, label `0`): `T=[22.2, 32.7] °C`, `Vib=[0, 50]`
- `normal_varied.log` (`1,144` rows, label `0`): `T=[25.4, 26.1] °C`, `Vib=[0, 29]`
- `fault_stall.log` (`972` rows, label `1`): `T=[21.3, 23.0] °C`, `Vib=[0, 98]`
- `fault_vibration.log` (`156` rows, label `1`): `T=[26.3, 26.5] °C`, `Vib=[2, 89]`
- `fault_heat.log` (`221` rows, label `1`): `T=[22.7, 23.6] °C`, `Vib=[0, 11]` *(note: file header contains truncated `RMAL` lines before valid telemetry)*
- `fault_cold.log` (`54` rows, label `1`): `T=[22.4, 22.5] °C`, `Vib=[0, 14]`

**Known Dataset Limitations**:
- All 6 logs were captured with `M=RUN` (zero `STOP` samples) and modest temperature deltas; `fault_heat.log` and `fault_cold.log` overlap substantially with `normal.log` in static temperature/vibration ranges.
- Cross-session F1 (`0.629` for `MLP(16,8)`) is lower than within-session temporal F1 (`0.780`) because fault modalities differ across files (`fault_stall` vs. `fault_vibration`). Collecting fresh multi-session labeled faults under the new V2 firmware is recommended before production reliance.

---

## 3. Model Benchmark (Measured from `ml/evaluation_report.json`)

| Model | Temporal Acc | Temporal P | Temporal R | Temporal F1 | Cross-Session Mean F1 |
| :--- | :---: | :---: | :---: | :---: | :---: |
| `OneClassSVM_legacy_g0.001` | 0.721 | 0.650 | 0.501 | 0.566 | 0.545 |
| `OneClassSVM_tuned_g0.05` | 0.693 | 0.614 | 0.421 | 0.499 | 0.550 |
| `IsolationForest_50` | 0.696 | 0.616 | 0.433 | 0.508 | 0.613 |
| `LogisticRegression` | 0.875 | 0.895 | 0.742 | 0.811 | 0.375 |
| `DecisionTree_d4` | 0.965 | 0.930 | 0.976 | 0.953 | 0.336 |
| `RandomForest_12_d4` | 0.864 | 0.809 | 0.820 | 0.815 | 0.446 |
| **`MLP_16_8` (Selected)** | **0.841** | **0.783** | **0.778** | **0.780** | **0.629** |

**Why `MLP_16_8` Was Selected**:
- Highest cross-session generalization (`0.629` mean F1), avoiding the severe session overfitting of `DecisionTree_d4` (`0.953` temporal -> `0.336` cross-session).
- Tiny footprint: **305 `float32` parameters (~1,220 bytes `.rodata`)**, zero heap allocation, and calibrated continuous probability output (`0.0..1.0`) enabling both `CMD,SLOW` (`>= 0.50`) and `CMD,STOP` (`>= 0.85`).

### Held-Out Temporal Confusion Matrix (`1,164` test rows)
```text
                Predicted Normal   Predicted Anomaly
Actual Normal         650                 91
Actual Anomaly         94                329
```
- Normal F1: `0.8754` | Anomaly F1: `0.7805` | Overall Accuracy: `84.11%`.
