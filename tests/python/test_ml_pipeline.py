"""
Automated Python tests for dataset parsing, leak-free feature extraction,
C-vs-Python ML inference equivalence, and closed-loop log replay simulation.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import numpy as np
import pandas as pd
import pytest

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(REPO_ROOT / "ml"))

import train_and_export as ml  # noqa: E402


def _compile_host_binary(src: Path, out_bin: Path) -> Path:
    cmd = [
        "gcc",
        "-std=c99",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-I",
        str(REPO_ROOT / "shared" / "edgeai_protocol" / "include"),
        "-I",
        str(REPO_ROOT / "ESP32" / "main"),
        str(src),
        str(REPO_ROOT / "shared" / "edgeai_protocol" / "src" / "edgeai_protocol.c"),
        str(REPO_ROOT / "shared" / "edgeai_protocol" / "src" / "edgeai_safety.c"),
        str(REPO_ROOT / "ESP32" / "main" / "features.c"),
        "-lm",
        "-o",
        str(out_bin),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    assert res.returncode == 0, f"GCC compile failed:\n{res.stderr}"
    return out_bin


def test_parse_logs_and_nonempty_dataset() -> None:
    df = ml.load_dataset(REPO_ROOT / "data" / "logs")
    assert len(df) == 3869
    assert set(ml.FEATURES).issubset(df.columns)
    assert not df[ml.FEATURES].isna().any().any()


def test_causal_features_no_future_leakage() -> None:
    raw = pd.DataFrame(
        {
            "t_motor": [25.0 + 0.1 * i for i in range(30)],
            "t_amb": [25.0] * 30,
            "delta_t": [0.1 * i for i in range(30)],
            "dt_dt": [0.1] * 30,
            "vib": [5.0 + (i % 4) for i in range(30)],
            "dvib_dt": [0.5] * 30,
            "motor_on": [1] * 30,
            "label": [0] * 30,
            "session": ["test"] * 30,
        }
    )
    f_orig = ml.extract_session_features(raw)

    raw_mutated = raw.copy()
    raw_mutated.loc[20:, "delta_t"] = 99.0
    raw_mutated.loc[20:, "vib"] = 999.0
    f_mut = ml.extract_session_features(raw_mutated)

    # First 20 rows must be strictly bit-identical regardless of future tampering
    pd.testing.assert_frame_equal(f_orig.iloc[:20], f_mut.iloc[:20])


def test_temporal_block_split_has_purge_gap() -> None:
    df = ml.load_dataset(REPO_ROOT / "data" / "logs")
    tr_df, te_df = ml.temporal_block_split(df, train_frac=0.70, purge_gap=10)
    assert len(tr_df) + len(te_df) < len(df)
    assert set(tr_df["label"].unique()) == {0, 1}
    assert set(te_df["label"].unique()) == {0, 1}


def test_c_unit_tests_pass(tmp_path: Path) -> None:
    exe_name = "test_edgeai.exe" if sys.platform == "win32" else "test_edgeai"
    bin_path = _compile_host_binary(
        REPO_ROOT / "tests" / "c_tests" / "test_edgeai.c",
        tmp_path / exe_name,
    )
    res = subprocess.run([str(bin_path)], capture_output=True, text=True)
    assert res.returncode == 0, f"C unit tests failed:\n{res.stdout}\n{res.stderr}"
    assert "PASSED" in res.stdout


def test_python_vs_c_inference_equivalence(tmp_path: Path) -> None:
    vec_path = REPO_ROOT / "ml" / "parity_vectors.npz"
    assert vec_path.exists(), "Run ml/train_and_export.py first to generate parity_vectors.npz"
    data = np.load(vec_path)
    X_raw = data["X_raw"]
    py_prob = data["y_prob"]
    py_pred = data["y_pred"]

    csv_path = tmp_path / "parity.csv"
    np.savetxt(csv_path, X_raw, delimiter=",", fmt="%.7g")

    exe_name = "replay_and_parity.exe" if sys.platform == "win32" else "replay_and_parity"
    bin_path = _compile_host_binary(
        REPO_ROOT / "tests" / "c_tests" / "replay_and_parity.c",
        tmp_path / exe_name,
    )
    res = subprocess.run([str(bin_path), "--parity", str(csv_path)], capture_output=True, text=True)
    assert res.returncode == 0, f"Parity binary failed:\n{res.stderr}"

    lines = [ln.strip() for ln in res.stdout.splitlines() if ln.strip()]
    assert len(lines) == len(py_prob)
    c_scores = np.array([float(ln.split(",")[0]) for ln in lines], dtype=np.float32)
    c_preds = np.array([int(ln.split(",")[1]) for ln in lines], dtype=np.int32)

    max_diff = float(np.max(np.abs(c_scores - py_prob)))
    assert max_diff < 1e-4, f"Float parity drift too high: {max_diff}"
    assert np.array_equal(c_preds, py_pred), "Class prediction mismatch between Python and C!"


def test_closed_loop_log_replay_all_sessions(tmp_path: Path) -> None:
    exe_name = "replay_and_parity.exe" if sys.platform == "win32" else "replay_and_parity"
    bin_path = _compile_host_binary(
        REPO_ROOT / "tests" / "c_tests" / "replay_and_parity.c",
        tmp_path / exe_name,
    )
    for fname, _, _ in ml.SESSION_SPECS:
        log_path = REPO_ROOT / "data" / "logs" / fname
        res = subprocess.run([str(bin_path), "--replay", str(log_path)], capture_output=True, text=True)
        assert res.returncode == 0, f"Replay failed for {fname}: {res.stderr}"
        assert "REPLAY file=" in res.stdout
