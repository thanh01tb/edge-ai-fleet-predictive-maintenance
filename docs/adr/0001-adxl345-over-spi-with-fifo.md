# ADR 0001: ADXL345 over SPI with FIFO watermark interrupt

- Status: accepted
- Date: 2026-12-01

## Context

Fan faults (imbalance, obstruction, loose mount) show up as changes at the rotation frequency
(~15–50 Hz for 900–3000 RPM fans), its harmonics and the blade-pass frequency (7–9 blades × f_rot, up to ~450 Hz).
We need a 3-axis accelerometer with a sample rate comfortably above 2 × 450 Hz, cheap enough for 3–5 nodes,
and an acquisition path that never drops samples while Wi-Fi, TLS and inference run on the same chip.

## Decision

- **Sensor:** ADXL345 at 1600 Hz ODR, ±4 g, full resolution (3.9 mg/LSB). Bandwidth 800 Hz covers blade-pass harmonics.
- **Bus:** 4-wire SPI at up to 5 MHz. I2C at 400 kHz would spend most of the bus time on 1600 × 6-byte reads
  plus addressing overhead, and the datasheet recommends SPI ≥ 2 MHz for 1600/3200 Hz.
- **Acquisition:** hardware FIFO (32 samples) in stream mode, watermark at 16 → INT1 → task notification.
  ~100 wake-ups/s instead of 1600; tolerates up to 20 ms of task latency before data loss.
- **Missed-edge guard:** the task waits on the notification with a 50 ms timeout and drains the FIFO anyway,
  so a lost rising edge cannot stall acquisition; timeouts are counted and reported.

## Alternatives considered

| Option | Why not (for now) |
| --- | --- |
| MPU6050 | Gyro not needed; noisier accel; I2C only |
| ADXL355 / IIS3DWB | Much better noise and bandwidth (IIS3DWB: 26.7 kHz), but 5–10× the price per node |
| MEMS microphone (INMP441) | Out of scope for phase 1; possible later as a second modality |
| Polling DATA_READY per sample | 1600 interrupts/s, fragile under Wi-Fi load |

## Consequences

- Effective analysis band 0–800 Hz; bearing defect frequencies in the kHz range are out of reach (acceptable for fans).
- Per-sample timing comes from the sensor clock (±~1 % tolerance), not the ESP32; the host estimates the real rate per session.
- Sensor mounting becomes a dominant source of variance → fixed mounting procedure and photos per node.
