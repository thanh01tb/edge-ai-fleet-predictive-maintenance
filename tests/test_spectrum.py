"""Tests for the reference spectrum and the capture parser. Run: pytest -q"""
import numpy as np
import pytest

from ml.collect.serial_capture import SessionStats, parse_data_line
from ml.features.fft_check import analyse
from ml.features.spectrum import FS, N_FFT, amplitude_spectrum, frames, hann, top_peaks


def synthetic_fan(rpm=2400.0, seconds=5.0, amp_g=0.05, seed=0):
    """Gravity on z + 1x and 2x rotation tones + white noise, in g."""
    rng = np.random.default_rng(seed)
    t = np.arange(int(seconds * FS)) / FS
    f = rpm / 60.0
    x = amp_g * np.sin(2 * np.pi * f * t) + 0.3 * amp_g * np.sin(2 * np.pi * 2 * f * t)
    y = 0.5 * amp_g * np.cos(2 * np.pi * f * t)
    z = 1.0 + 0.2 * amp_g * np.sin(2 * np.pi * f * t)
    sig = np.stack([x, y, z], axis=1)
    return sig + rng.normal(0, 0.004, sig.shape)


def test_hann_matches_doc_formula():
    assert np.allclose(hann(N_FFT), np.hanning(N_FFT))
    assert hann()[0] == pytest.approx(0.0) and hann()[-1] == pytest.approx(0.0)


def test_sine_amplitude_is_preserved():
    # 50 Hz is exactly on bin 32 (50 / 1.5625): amplitude should be recovered ~exactly
    t = np.arange(N_FFT) / FS
    frame = 0.1 * np.sin(2 * np.pi * 50.0 * t)
    freqs, amp = amplitude_spectrum(frame)
    k = int(np.argmax(amp))
    assert freqs[k] == pytest.approx(50.0)
    assert amp[k] == pytest.approx(0.1, rel=0.02)


def test_frames_overlap():
    x = np.arange(4096)
    fr = frames(x)
    assert fr.shape == (7, N_FFT)
    assert fr[1, 0] == 512


def test_peak_found_at_rpm_over_60():
    sig = synthetic_fan(rpm=2400.0)
    report, freqs, amp = analyse(sig, FS, rpm=2400.0)
    assert report["f_rot_check"] == "PASS"
    assert abs(report["peak_near_f_rot_hz"] - 40.0) <= FS / N_FFT
    assert report["gravity_norm_g"] == pytest.approx(1.0, abs=0.01)
    top_x = top_peaks(freqs, amp[:, 0], k=2)
    assert {round(f) for f, _ in top_x} <= {39, 40, 41, 78, 79, 80, 81}


def test_desk_still_has_no_strong_peak():
    rng = np.random.default_rng(1)
    sig = np.zeros((8000, 3)) + [0, 0, 1.0] + rng.normal(0, 0.004, (8000, 3))
    report, _, _ = analyse(sig, FS, rpm=2400.0)
    assert report["f_rot_check"] == "WEAK"


@pytest.mark.parametrize("line,expected", [
    ("D,10,1,-2,256\n", (10, 1, -2, 256)),
    ("D,10,1,-2\n", None),
    ("D,10,1,x,256\n", None),
    ("D,10,1,2,99999\n", None),
    ("I (123) node: rate=1600.0 Hz\n", None),
])
def test_parse_data_line(line, expected):
    assert parse_data_line(line) == expected


def test_session_stats_counts_gaps():
    s = SessionStats()
    for seq in [0, 1, 2, 5, 6, 10]:
        s.update(seq)
    assert s.samples == 6
    assert s.gaps == 2
    assert s.missing == 2 + 3
