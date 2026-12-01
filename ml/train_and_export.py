"""
Reproducible Edge-AI Training, Evaluation, and Deterministic C Exporter.

Fixes previous pipeline issues:
  - Eliminates scaler & train/test data leakage.
  - Uses causal per-session rolling-window statistical features (W=10, ddof=0).
  - Baseline-centers delta_t using the first 15 samples per session to remove
    uncalibrated LM35-vs-DHT11 sensor offset across recording days.
  - Benchmarks unsupervised & supervised lightweight models on both temporal-block
    and cross-session splits.
  - Exports deterministic single-precision C99 inference code directly to
    ESP32/main/model.h (replacing broken micromlgen varargs codegen).
"""

from __future__ import annotations

import json
import os
import re
import time
from pathlib import Path
from typing import Dict, List, Tuple

import joblib
import numpy as np
import pandas as pd
from sklearn.ensemble import IsolationForest, RandomForestClassifier
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import (
    accuracy_score,
    classification_report,
    confusion_matrix,
    precision_recall_fscore_support,
)
from sklearn.neural_network import MLPClassifier
from sklearn.preprocessing import StandardScaler
from sklearn.svm import OneClassSVM
from sklearn.tree import DecisionTreeClassifier

REPO_ROOT = Path(__file__).resolve().parent.parent
LOG_DIR = REPO_ROOT / "data" / "logs"
MODEL_HEADER_PATH = REPO_ROOT / "ESP32" / "main" / "model.h"
ARTIFACT_DIR = Path(__file__).resolve().parent

WINDOW_SIZE = 10
BASELINE_SAMPLES = 15

SESSION_SPECS: List[Tuple[str, int, str]] = [
    ("normal.log", 0, "normal_session_1"),
    ("normal_varied.log", 0, "normal_session_2"),
    ("fault_stall.log", 1, "fault_stall"),
    ("fault_vibration.log", 1, "fault_vibration"),
    ("fault_heat.log", 1, "fault_heat"),
    ("fault_cold.log", 1, "fault_cold"),
]

FEATURES: List[str] = [
    "dt_dev",
    "dt_dt",
    "vib",
    "dvib_dt",
    "dt_std10",
    "vib_mean10",
    "vib_std10",
    "vib_max10",
    "dvib_abs_mean10",
]

LOG_PATTERN = re.compile(
    r"T=([-\d.]+)\s+"
    r"Ta=([-\d.]+)\s+"
    r"dT=([-\d.]+)\s+"
    r"dTdt=([-\d.]+)\s+"
    r"Vib=(\d+)\s+"
    r"dVib=([-\d.]+)\s+"
    r"M=(\w+)"
)


def parse_log_file(path: Path, label: int, session_id: str) -> pd.DataFrame:
    """Parse one ESP32 telemetry log file into raw chronological rows."""
    rows: List[Dict[str, object]] = []
    with open(path, "r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            m = LOG_PATTERN.search(line)
            if not m:
                continue
            rows.append(
                {
                    "t_motor": float(m.group(1)),
                    "t_amb": float(m.group(2)),
                    "delta_t": float(m.group(3)),
                    "dt_dt": float(m.group(4)),
                    "vib": float(m.group(5)),
                    "dvib_dt": float(m.group(6)),
                    "motor_on": 1 if m.group(7) == "RUN" else 0,
                    "label": int(label),
                    "session": session_id,
                }
            )
    return pd.DataFrame(rows)


def extract_session_features(
    df_session: pd.DataFrame,
    window: int = WINDOW_SIZE,
    baseline_n: int = BASELINE_SAMPLES,
) -> pd.DataFrame:
    """Compute causal rolling-window statistical features (zero cross-session leak).

    Matches ESP32/main/features.c sample-for-sample (ddof=0).
    """
    if df_session.empty:
        return df_session.copy()

    out = df_session.copy().reset_index(drop=True)
    n = len(out)

    dt_vals = out["delta_t"].to_numpy(dtype=np.float64)
    vib_vals = out["vib"].to_numpy(dtype=np.float64)
    dvib_vals = out["dvib_dt"].to_numpy(dtype=np.float64)

    dt_dev = np.zeros(n, dtype=np.float64)
    dt_std10 = np.zeros(n, dtype=np.float64)
    vib_mean10 = np.zeros(n, dtype=np.float64)
    vib_std10 = np.zeros(n, dtype=np.float64)
    vib_max10 = np.zeros(n, dtype=np.float64)
    dvib_abs_mean10 = np.zeros(n, dtype=np.float64)

    base_sum = 0.0
    base_cnt = 0
    baseline_dt = 0.0

    for i in range(n):
        if base_cnt < baseline_n:
            base_sum += dt_vals[i]
            base_cnt += 1
            baseline_dt = base_sum / float(base_cnt)
        dt_dev[i] = dt_vals[i] - baseline_dt

        start = max(0, i - window + 1)
        win_dt = dt_vals[start : i + 1]
        win_vib = vib_vals[start : i + 1]
        win_dvib = np.abs(dvib_vals[start : i + 1])

        dt_std10[i] = float(np.std(win_dt, ddof=0))
        vib_mean10[i] = float(np.mean(win_vib))
        vib_std10[i] = float(np.std(win_vib, ddof=0))
        vib_max10[i] = float(np.max(win_vib))
        dvib_abs_mean10[i] = float(np.mean(win_dvib))

    out["dt_dev"] = dt_dev
    out["dt_std10"] = dt_std10
    out["vib_mean10"] = vib_mean10
    out["vib_std10"] = vib_std10
    out["vib_max10"] = vib_max10
    out["dvib_abs_mean10"] = dvib_abs_mean10
    return out


def load_dataset(log_dir: Path = LOG_DIR) -> pd.DataFrame:
    """Load all available log sessions and compute per-session features."""
    frames: List[pd.DataFrame] = []
    for fname, label, sess_id in SESSION_SPECS:
        p = log_dir / fname
        if not p.exists():
            continue
        raw_df = parse_log_file(p, label=label, session_id=sess_id)
        if raw_df.empty:
            continue
        feat_df = extract_session_features(raw_df)
        frames.append(feat_df)
    if not frames:
        raise FileNotFoundError(f"No valid log files found in {log_dir}")
    return pd.concat(frames, ignore_index=True)


def temporal_block_split(
    df: pd.DataFrame, train_frac: float = 0.70, purge_gap: int = WINDOW_SIZE
) -> Tuple[pd.DataFrame, pd.DataFrame]:
    """Split each session chronologically with a purge gap to prevent window leakage."""
    tr_parts, te_parts = [], []
    for _, g in df.groupby("session", sort=False):
        cut = int(len(g) * train_frac)
        tr_end = max(1, cut - purge_gap)
        tr_parts.append(g.iloc[:tr_end])
        te_parts.append(g.iloc[cut:])
    return pd.concat(tr_parts, ignore_index=True), pd.concat(te_parts, ignore_index=True)


def evaluate_candidate_models(df: pd.DataFrame) -> Dict[str, object]:
    """Benchmark unsupervised and supervised models without data leakage."""
    tr_df, te_df = temporal_block_split(df)

    fold1_tr = df[df["session"].isin(["normal_session_1", "fault_stall", "fault_heat"])]
    fold1_te = df[df["session"].isin(["normal_session_2", "fault_vibration", "fault_cold"])]

    fold2_tr = fold1_te
    fold2_te = fold1_tr

    def _run_split(train_df: pd.DataFrame, test_df: pd.DataFrame, clf_builder, unsupervised: bool):
        scaler = StandardScaler()
        if unsupervised:
            norm_tr = train_df[train_df["label"] == 0][FEATURES].to_numpy(dtype=np.float64)
            scaler.fit(norm_tr)
            X_tr = scaler.transform(norm_tr)
        else:
            X_tr = scaler.fit_transform(train_df[FEATURES].to_numpy(dtype=np.float64))
        y_tr = train_df["label"].to_numpy(dtype=int)
        X_te = scaler.transform(test_df[FEATURES].to_numpy(dtype=np.float64))
        y_te = test_df["label"].to_numpy(dtype=int)

        clf = clf_builder()
        if unsupervised:
            clf.fit(X_tr)
            y_pred = np.where(clf.predict(X_te) == -1, 1, 0)
        else:
            clf.fit(X_tr, y_tr)
            y_pred = clf.predict(X_te)

        t0 = time.perf_counter()
        _ = clf.predict(X_te[: min(100, len(X_te))])
        dt_ms = (time.perf_counter() - t0) * 1000.0

        acc = float(accuracy_score(y_te, y_pred))
        p, r, f1, _ = precision_recall_fscore_support(
            y_te, y_pred, pos_label=1, average="binary", zero_division=0
        )
        cm = confusion_matrix(y_te, y_pred, labels=[0, 1]).tolist()
        return {
            "accuracy": round(acc, 4),
            "precision": round(float(p), 4),
            "recall": round(float(r), 4),
            "f1": round(float(f1), 4),
            "confusion_matrix": cm,
            "python_batch_ms": round(dt_ms, 3),
        }

    candidates = [
        ("OneClassSVM_legacy_g0.001", lambda: OneClassSVM(kernel="rbf", gamma=0.001, nu=0.1), True),
        ("OneClassSVM_tuned_g0.05", lambda: OneClassSVM(kernel="rbf", gamma=0.05, nu=0.1), True),
        (
            "IsolationForest_50",
            lambda: IsolationForest(n_estimators=50, contamination=0.1, random_state=42),
            True,
        ),
        (
            "LogisticRegression",
            lambda: LogisticRegression(class_weight="balanced", max_iter=500, random_state=42),
            False,
        ),
        (
            "DecisionTree_d4",
            lambda: DecisionTreeClassifier(max_depth=4, class_weight="balanced", random_state=42),
            False,
        ),
        (
            "RandomForest_12_d4",
            lambda: RandomForestClassifier(
                n_estimators=12, max_depth=4, class_weight="balanced", random_state=42
            ),
            False,
        ),
        (
            "MLP_16_8",
            lambda: MLPClassifier(
                hidden_layer_sizes=(16, 8),
                activation="relu",
                alpha=1e-3,
                max_iter=1500,
                random_state=42,
            ),
            False,
        ),
    ]

    results: Dict[str, object] = {}
    for name, builder, unsup in candidates:
        res_temp = _run_split(tr_df, te_df, builder, unsup)
        res_f1 = _run_split(fold1_tr, fold1_te, builder, unsup)
        res_f2 = _run_split(fold2_tr, fold2_te, builder, unsup)
        mean_cross_f1 = round((res_f1["f1"] + res_f2["f1"]) / 2.0, 4)
        results[name] = {
            "temporal_block": res_temp,
            "cross_session_fold1": res_f1,
            "cross_session_fold2": res_f2,
            "mean_cross_session_f1": mean_cross_f1,
        }
    return results


def export_mlp_to_c_header(
    mlp: MLPClassifier, scaler: StandardScaler, out_path: Path = MODEL_HEADER_PATH
) -> int:
    """Export trained MLP(16,8) + StandardScaler to pure C99 single-precision header."""
    if len(mlp.coefs_) != 3:
        raise ValueError(f"Expected 3 weight matrices (2 hidden + 1 output), got {len(mlp.coefs_)}")

    w0, w1, w2 = [w.astype(np.float32) for w in mlp.coefs_]
    b0, b1, b2 = [b.astype(np.float32) for b in mlp.intercepts_]
    mean = scaler.mean_.astype(np.float32)
    std = np.where(scaler.scale_ == 0.0, 1.0, scaler.scale_).astype(np.float32)

    n_in, n_h1 = w0.shape
    _, n_h2 = w1.shape
    _, n_out = w2.shape
    assert n_in == len(FEATURES) and n_out == 1

    def fmt_1d(arr: np.ndarray) -> str:
        return ", ".join(f"{float(v):.8e}f" for v in arr)

    def fmt_2d(mat: np.ndarray) -> str:
        rows = []
        for r in range(mat.shape[0]):
            rows.append("    {" + ", ".join(f"{float(v):.8e}f" for v in mat[r]) + "}")
        return ",\n".join(rows)

    param_count = w0.size + b0.size + w1.size + b1.size + w2.size + b2.size

    code = f"""/*
 * Auto-generated by ml/train_and_export.py (deterministic single-precision C99)
 * Model: MLPClassifier ({n_in} -> {n_h1} -> {n_h2} -> {n_out}, ReLU + Sigmoid)
 * Parameters: {param_count} floats (~{param_count * 4} bytes in .rodata)
 */

#ifndef EDGEAI_MODEL_H
#define EDGEAI_MODEL_H

#include <math.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {{
#endif

#define EDGEAI_NUM_FEATURES {n_in}
#define EDGEAI_MLP_H1       {n_h1}
#define EDGEAI_MLP_H2       {n_h2}

static const float EDGEAI_FEAT_MEAN[EDGEAI_NUM_FEATURES] = {{ {fmt_1d(mean)} }};
static const float EDGEAI_FEAT_STD[EDGEAI_NUM_FEATURES]  = {{ {fmt_1d(std)} }};

static const float EDGEAI_W0[EDGEAI_NUM_FEATURES][EDGEAI_MLP_H1] = {{
{fmt_2d(w0)}
}};
static const float EDGEAI_B0[EDGEAI_MLP_H1] = {{ {fmt_1d(b0)} }};

static const float EDGEAI_W1[EDGEAI_MLP_H1][EDGEAI_MLP_H2] = {{
{fmt_2d(w1)}
}};
static const float EDGEAI_B1[EDGEAI_MLP_H2] = {{ {fmt_1d(b1)} }};

static const float EDGEAI_W2[EDGEAI_MLP_H2] = {{ {fmt_1d(w2.reshape(-1))} }};
static const float EDGEAI_B2 = {float(b2[0]):.8e}f;

static inline float edgeai_model_predict_score(const float raw_features[EDGEAI_NUM_FEATURES]) {{
    float x[EDGEAI_NUM_FEATURES];
    for (int i = 0; i < EDGEAI_NUM_FEATURES; i++) {{
        float s = EDGEAI_FEAT_STD[i];
        x[i] = (raw_features[i] - EDGEAI_FEAT_MEAN[i]) / (s > 1e-6f ? s : 1.0f);
    }}

    float h1[EDGEAI_MLP_H1];
    for (int j = 0; j < EDGEAI_MLP_H1; j++) {{
        float acc = EDGEAI_B0[j];
        for (int i = 0; i < EDGEAI_NUM_FEATURES; i++) {{
            acc += x[i] * EDGEAI_W0[i][j];
        }}
        h1[j] = (acc > 0.0f) ? acc : 0.0f;
    }}

    float h2[EDGEAI_MLP_H2];
    for (int k = 0; k < EDGEAI_MLP_H2; k++) {{
        float acc = EDGEAI_B1[k];
        for (int j = 0; j < EDGEAI_MLP_H1; j++) {{
            acc += h1[j] * EDGEAI_W1[j][k];
        }}
        h2[k] = (acc > 0.0f) ? acc : 0.0f;
    }}

    float logit = EDGEAI_B2;
    for (int k = 0; k < EDGEAI_MLP_H2; k++) {{
        logit += h2[k] * EDGEAI_W2[k];
    }}

    if (logit > 20.0f)  return 1.0f;
    if (logit < -20.0f) return 0.0f;
    return 1.0f / (1.0f + expf(-logit));
}}

static inline int edgeai_model_predict_class(
    const float raw_features[EDGEAI_NUM_FEATURES],
    float slow_threshold,
    float stop_threshold) {{
    float score = edgeai_model_predict_score(raw_features);
    if (score >= stop_threshold) return 2; /* STOP */
    if (score >= slow_threshold) return 1; /* SLOW */
    return 0;                              /* NORMAL */
}}

#ifdef __cplusplus
}}
#endif

#endif /* EDGEAI_MODEL_H */
"""
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write(code)
    return param_count


def train_final_and_export(df: pd.DataFrame) -> Dict[str, object]:
    """Train final MLP(16,8) on temporal training split, evaluate on held-out test, and export."""
    tr_df, te_df = temporal_block_split(df)
    scaler = StandardScaler()
    X_tr = scaler.fit_transform(tr_df[FEATURES].to_numpy(dtype=np.float64))
    y_tr = tr_df["label"].to_numpy(dtype=int)
    X_te = scaler.transform(te_df[FEATURES].to_numpy(dtype=np.float64))
    y_te = te_df["label"].to_numpy(dtype=int)

    mlp = MLPClassifier(
        hidden_layer_sizes=(16, 8),
        activation="relu",
        alpha=1e-3,
        max_iter=1500,
        random_state=42,
    )
    mlp.fit(X_tr, y_tr)
    y_pred = mlp.predict(X_te)
    y_prob = mlp.predict_proba(X_te)[:, 1]

    cm = confusion_matrix(y_te, y_pred, labels=[0, 1])
    report_str = classification_report(
        y_te, y_pred, target_names=["Normal", "Anomaly"], digits=4, zero_division=0
    )

    param_count = export_mlp_to_c_header(mlp, scaler, MODEL_HEADER_PATH)
    joblib.dump({"model": mlp, "scaler": scaler, "features": FEATURES}, ARTIFACT_DIR / "model_artifact.pkl")

    # Also save test vectors for Python-vs-C equivalence verification
    np.savez(
        ARTIFACT_DIR / "parity_vectors.npz",
        X_raw=te_df[FEATURES].to_numpy(dtype=np.float32),
        y_prob=y_prob.astype(np.float32),
        y_pred=y_pred.astype(np.int32),
    )

    return {
        "n_total": int(len(df)),
        "n_train": int(len(tr_df)),
        "n_test": int(len(te_df)),
        "param_count": param_count,
        "flash_bytes_est": param_count * 4,
        "test_accuracy": round(float(accuracy_score(y_te, y_pred)), 4),
        "test_confusion_matrix": cm.tolist(),
        "classification_report": report_str,
    }


def main() -> None:
    df = load_dataset(LOG_DIR)
    print(f"Loaded {len(df)} rows across {df['session'].nunique()} sessions:")
    print(df.groupby(["session", "label"]).size().to_string())

    bench = evaluate_candidate_models(df)
    print("\nModel Benchmark (Leak-Free Temporal Block & Cross-Session Splits):")
    for name, metrics in bench.items():
        tb = metrics["temporal_block"]
        f1_c = metrics["mean_cross_session_f1"]
        print(
            f"  {name:26s} | Temporal: acc={tb['accuracy']:.3f} P={tb['precision']:.3f} "
            f"R={tb['recall']:.3f} F1={tb['f1']:.3f} | Cross-Sess Mean F1={f1_c:.3f}"
        )

    final_info = train_final_and_export(df)
    print("\nSelected Deployed Model: MLPClassifier(16,8) ->", MODEL_HEADER_PATH)
    print(f"Parameters: {final_info['param_count']} floats (~{final_info['flash_bytes_est']} bytes)")
    print("Temporal Held-Out Test Confusion Matrix [[TN, FP], [FN, TP]]:", final_info["test_confusion_matrix"])
    print(final_info["classification_report"])

    full_report = {
        "features": FEATURES,
        "window_size": WINDOW_SIZE,
        "baseline_samples": BASELINE_SAMPLES,
        "sessions": df.groupby(["session", "label"]).size().to_dict(),
        "benchmark": bench,
        "deployed_model": final_info,
    }
    # Convert tuple keys to strings for JSON serialization
    full_report["sessions"] = {f"{k[0]} (label={k[1]})": int(v) for k, v in full_report["sessions"].items()}

    with open(ARTIFACT_DIR / "evaluation_report.json", "w", encoding="utf-8") as f:
        json.dump(full_report, f, indent=2)
    with open(ARTIFACT_DIR / "confusion_matrix.txt", "w", encoding="utf-8") as f:
        f.write("Held-Out Temporal Test Confusion Matrix (rows=true [Normal, Anomaly], cols=pred):\n")
        f.write(str(final_info["test_confusion_matrix"]) + "\n\n")
        f.write(final_info["classification_report"] + "\n")


if __name__ == "__main__":
    main()
