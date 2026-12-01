"""Reference spectrum computation (Python side).

This is the ground truth the on-chip DSP (ESP-DSP, week 2) must match within 1e-3.
Conventions follow the project doc, section 7.2:
    N = 1024, hop = 512, symmetric Hann  w[n] = 0.5 * (1 - cos(2*pi*n / (N-1)))
"""
from __future__ import annotations

import numpy as np

N_FFT = 1024
HOP = 512
FS = 1600.0
MG_PER_LSB = 3.9


def hann(n: int = N_FFT) -> np.ndarray:
    k = np.arange(n)
    return 0.5 * (1.0 - np.cos(2.0 * np.pi * k / (n - 1)))


def raw_to_g(raw: np.ndarray) -> np.ndarray:
    return raw.astype(np.float64) * (MG_PER_LSB / 1000.0)


def frames(x: np.ndarray, n: int = N_FFT, hop: int = HOP) -> np.ndarray:
    """Split (T,) or (T, C) signal into (num_frames, n[, C]) with 50% overlap."""
    if len(x) < n:
        raise ValueError(f"need at least {n} samples, got {len(x)}")
    count = 1 + (len(x) - n) // hop
    idx = np.arange(n)[None, :] + hop * np.arange(count)[:, None]
    return x[idx]


def amplitude_spectrum(frame: np.ndarray, fs: float = FS) -> tuple[np.ndarray, np.ndarray]:
    """Single-sided amplitude spectrum of one frame (per channel), DC removed.

    Returns (freqs[n//2], amp[n//2, ...]). Amplitude is in the input unit (g),
    scaled so a pure sine of amplitude A shows a peak of ~A.
    """
    n = frame.shape[0]
    w = hann(n)
    centred = frame - frame.mean(axis=0, keepdims=True)
    shape = (n,) + (1,) * (frame.ndim - 1)
    X = np.fft.rfft(centred * w.reshape(shape), axis=0)[: n // 2]
    amp = np.abs(X) * 2.0 / w.sum()
    freqs = np.arange(n // 2) * fs / n
    return freqs, amp


def mean_spectrum(x_g: np.ndarray, fs: float = FS) -> tuple[np.ndarray, np.ndarray]:
    """Average amplitude spectrum over all 50%-overlap frames (Welch-style, no PSD scaling)."""
    fr = frames(x_g)
    spectra = [amplitude_spectrum(f, fs)[1] for f in fr]
    freqs = np.arange(N_FFT // 2) * fs / N_FFT
    return freqs, np.mean(spectra, axis=0)


def top_peaks(freqs: np.ndarray, amp: np.ndarray, k: int = 5, f_min: float = 5.0,
              min_sep_hz: float = 5.0) -> list[tuple[float, float]]:
    """Return the k largest local maxima above f_min, at least min_sep_hz apart."""
    order = np.argsort(amp)[::-1]
    peaks: list[tuple[float, float]] = []
    for i in order:
        f = freqs[i]
        if f < f_min:
            continue
        if 0 < i < len(amp) - 1 and not (amp[i] >= amp[i - 1] and amp[i] >= amp[i + 1]):
            continue
        if all(abs(f - pf) >= min_sep_hz for pf, _ in peaks):
            peaks.append((float(f), float(amp[i])))
        if len(peaks) == k:
            break
    return peaks
