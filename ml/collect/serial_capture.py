#!/usr/bin/env python3
"""Record one labelled session of raw ADXL345 samples streamed by the node.

The firmware prints one line per sample:  D,<seq>,<x>,<y>,<z>   (raw LSB, 3.9 mg/LSB)
Every other line (ESP_LOG output) is echoed to the terminal and not stored.

Output follows the S3 layout from the project doc, section 7.1:
    <out>/raw/date=YYYY-MM-DD/thing=<node>/label=<label>/<session_id>.csv
    <out>/raw/date=YYYY-MM-DD/thing=<node>/label=<label>/<session_id>.json   (metadata)

Example (week 1, sensor lying on the desk):
    python ml/collect/serial_capture.py --port /dev/ttyUSB0 --node node-01 \
        --label desk_still --seconds 30
"""
from __future__ import annotations

import argparse
import csv
import datetime as dt
import json
import sys
import time
import uuid
from pathlib import Path

MG_PER_LSB = 3.9
NOMINAL_FS = 1600.0


def parse_data_line(line: str) -> tuple[int, int, int, int] | None:
    """Return (seq, x, y, z) for a valid 'D,...' line, else None."""
    if not line.startswith("D,"):
        return None
    parts = line.strip().split(",")
    if len(parts) != 5:
        return None
    try:
        seq, x, y, z = (int(p) for p in parts[1:])
    except ValueError:
        return None
    # Full-res +-4 g fits in 11 bits; anything bigger is a corrupted line
    if not all(-4096 <= v <= 4095 for v in (x, y, z)):
        return None
    return seq, x, y, z


class SessionStats:
    def __init__(self) -> None:
        self.samples = 0
        self.gaps = 0
        self.missing = 0
        self.bad_lines = 0
        self.last_seq: int | None = None

    def update(self, seq: int) -> None:
        if self.last_seq is not None and seq != self.last_seq + 1:
            self.gaps += 1
            if seq > self.last_seq:
                self.missing += seq - self.last_seq - 1
        self.last_seq = seq
        self.samples += 1


def session_paths(out: Path, node: str, label: str) -> tuple[Path, Path, str]:
    now = dt.datetime.now(dt.timezone.utc)
    session_id = now.strftime("%Y%m%dT%H%M%SZ") + "-" + uuid.uuid4().hex[:6]
    folder = out / "raw" / f"date={now:%Y-%m-%d}" / f"thing={node}" / f"label={label}"
    folder.mkdir(parents=True, exist_ok=True)
    return folder / f"{session_id}.csv", folder / f"{session_id}.json", session_id


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True, help="e.g. /dev/ttyUSB0, /dev/ttyACM0, COM5")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--node", required=True, help="thing name, e.g. node-01")
    ap.add_argument("--label", required=True, help="normal, imbalance, obstruction, loose_mount, desk_still, ...")
    ap.add_argument("--pwm", type=int, default=None, help="fan PWM duty in percent (None = fan not driven)")
    ap.add_argument("--rpm", type=float, default=None, help="RPM if known (from Tach from week 2, or fan spec)")
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--warmup", type=float, default=1.0, help="seconds to discard at start")
    ap.add_argument("--out", type=Path, default=Path("data"))
    ap.add_argument("--note", default="", help="free text, e.g. 'sensor screwed on fan frame, x axis radial'")
    args = ap.parse_args()

    try:
        import serial  # pyserial
    except ImportError:
        print("pip install pyserial", file=sys.stderr)
        return 1

    ser = serial.Serial()
    ser.port = args.port
    ser.baudrate = args.baud
    ser.timeout = 0.5
    # Don't toggle DTR/RTS on open: on DevKitC that resets the chip
    ser.dtr = False
    ser.rts = False
    ser.open()

    csv_path, meta_path, session_id = session_paths(args.out, args.node, args.label)
    stats = SessionStats()

    print(f"[capture] warming up {args.warmup:.1f}s ...", file=sys.stderr)
    t_warm_end = time.monotonic() + args.warmup
    while time.monotonic() < t_warm_end:
        ser.readline()
    ser.reset_input_buffer()

    print(f"[capture] recording {args.seconds:.0f}s -> {csv_path}", file=sys.stderr)
    t_start = time.monotonic()
    t_first = t_last = None
    with csv_path.open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["seq", "x", "y", "z"])
        while time.monotonic() - t_start < args.seconds:
            raw = ser.readline()
            if not raw:
                continue
            line = raw.decode("ascii", errors="replace")
            parsed = parse_data_line(line)
            if parsed is None:
                if line.startswith("D,"):
                    stats.bad_lines += 1
                elif line.strip():
                    print(line.rstrip(), file=sys.stderr)  # firmware log line
                continue
            now = time.monotonic()
            t_first = t_first or now
            t_last = now
            stats.update(parsed[0])
            w.writerow(parsed)
    ser.close()

    duration = (t_last - t_first) if (t_first and t_last) else 0.0
    fs_est = (stats.samples - 1) / duration if duration > 0 else None
    meta = {
        "session_id": session_id,
        "thing": args.node,
        "label": args.label,
        "pwm_percent": args.pwm,
        "rpm": args.rpm,
        "fs_nominal_hz": NOMINAL_FS,
        "fs_host_estimate_hz": round(fs_est, 2) if fs_est else None,
        "range_g": 4,
        "mg_per_lsb": MG_PER_LSB,
        "axes": ["x", "y", "z"],
        "samples": stats.samples,
        "seq_gaps": stats.gaps,
        "seq_missing": stats.missing,
        "bad_lines": stats.bad_lines,
        "started_utc": dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds"),
        "note": args.note,
        "firmware": "week1-stream",
    }
    meta_path.write_text(json.dumps(meta, indent=2))

    print(f"[capture] {stats.samples} samples, fs~{meta['fs_host_estimate_hz']} Hz, "
          f"gaps={stats.gaps} missing={stats.missing} bad_lines={stats.bad_lines}", file=sys.stderr)
    if stats.samples == 0:
        print("[capture] no data lines: wrong port/baud, or CONFIG_NODE_STREAM_RAW is off", file=sys.stderr)
        return 2
    if stats.missing > 0.001 * stats.samples:
        print("[capture] WARNING: >0.1% samples missing - check ring_overflow / fifo_full in the log", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
