#!/usr/bin/env python3
"""Sanity-check a captured session: gravity, noise floor and spectral peaks.

    python -m ml.features.fft_check data/raw/.../<session>.csv --rpm 2000

Prints a report and saves <session>_spectrum.png next to the CSV.
With --rpm, marks f_rot = RPM/60 and its harmonics and checks a peak is there
(phase-1 acceptance criterion: "spectrum has a peak exactly at RPM/60").
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

from ml.features.spectrum import FS, N_FFT, mean_spectrum, raw_to_g, top_peaks

AXES = ("x", "y", "z")


def load_session(csv_path: Path) -> tuple[np.ndarray, dict]:
    data = np.loadtxt(csv_path, delimiter=",", skiprows=1, dtype=np.int64)
    if data.ndim == 1:
        data = data[None, :]
    meta_path = csv_path.with_suffix(".json")
    meta = json.loads(meta_path.read_text()) if meta_path.exists() else {}
    return raw_to_g(data[:, 1:4]), meta


def analyse(x_g: np.ndarray, fs: float, rpm: float | None) -> tuple[dict, np.ndarray, np.ndarray]:
    df = fs / N_FFT
    mean = x_g.mean(axis=0)
    report: dict = {
        "samples": int(len(x_g)),
        "duration_s": round(len(x_g) / fs, 2),
        "mean_g": [round(float(v), 4) for v in mean],
        "gravity_norm_g": round(float(np.linalg.norm(mean)), 4),
        "std_mg": [round(float(v) * 1000, 2) for v in x_g.std(axis=0)],
        "resolution_hz": round(df, 3),
    }
    freqs, amp = mean_spectrum(x_g, fs)
    report["peaks"] = {}
    for c, name in enumerate(AXES):
        report["peaks"][name] = [(round(f, 2), round(a * 1000, 3)) for f, a in top_peaks(freqs, amp[:, c])]

    if rpm:
        f_rot = rpm / 60.0
        report["f_rot_hz"] = round(f_rot, 2)
        total = amp.sum(axis=1)
        # Tolerance: 2 bins, plus 5% because nominal fan RPM is only approximate before Tach (week 2)
        tol = max(2 * df, 0.05 * f_rot)
        band = (freqs > f_rot - tol) & (freqs < f_rot + tol)
        noise = np.median(total[freqs > 5])
        if band.any():
            i = np.argmax(np.where(band, total, -np.inf))
            report["peak_near_f_rot_hz"] = round(float(freqs[i]), 2)
            report["peak_to_median_ratio"] = round(float(total[i] / noise), 1)
            report["f_rot_check"] = "PASS" if total[i] > 5 * noise else "WEAK"
    return report, freqs, amp


def plot(freqs: np.ndarray, amp: np.ndarray, rpm: float | None, title: str, out: Path) -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    fig, ax = plt.subplots(figsize=(10, 4.5))
    for c, name in enumerate(AXES):
        ax.semilogy(freqs, amp[:, c] * 1000 + 1e-6, lw=1, label=name)
    if rpm:
        f_rot = rpm / 60.0
        for h in range(1, 6):
            if h * f_rot < freqs[-1]:
                ax.axvline(h * f_rot, color="grey", ls="--", lw=0.8)
        ax.text(f_rot, ax.get_ylim()[1], " RPM/60", va="top", fontsize=8, color="grey")
    ax.set_xlabel("Frequency (Hz)")
    ax.set_ylabel("Amplitude (mg)")
    ax.set_title(title)
    ax.set_xlim(0, freqs[-1])
    ax.grid(True, which="both", alpha=0.3)
    ax.legend()
    fig.tight_layout()
    fig.savefig(out, dpi=120)
    plt.close(fig)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("csv", type=Path)
    ap.add_argument("--rpm", type=float, default=None, help="overrides rpm in the metadata")
    ap.add_argument("--fs", type=float, default=None, help="sample rate (default: metadata estimate, else 1600)")
    ap.add_argument("--no-plot", action="store_true")
    args = ap.parse_args()

    x_g, meta = load_session(args.csv)
    rpm = args.rpm or meta.get("rpm")
    fs = args.fs or meta.get("fs_host_estimate_hz") or FS
    if len(x_g) < N_FFT:
        print(f"Only {len(x_g)} samples, need >= {N_FFT}", file=sys.stderr)
        return 1

    report, freqs, amp = analyse(x_g, fs, rpm)
    print(json.dumps(report, indent=2))

    g = report["gravity_norm_g"]
    if not 0.9 < g < 1.1:
        print(f"WARNING: |mean| = {g} g, expected ~1.0 g at rest. Check range/scale (DATA_FORMAT).",
              file=sys.stderr)

    if not args.no_plot:
        out = args.csv.with_name(args.csv.stem + "_spectrum.png")
        title = f"{meta.get('thing', '?')} / {meta.get('label', '?')} / fs={fs:.0f} Hz"
        plot(freqs, amp, rpm, title, out)
        print(f"saved {out}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
