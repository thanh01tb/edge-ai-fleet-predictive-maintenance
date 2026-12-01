# Edge AI Fleet for Predictive Maintenance

On-device ML for machine fault detection on an ESP32-S3 fleet, with a closed-loop MLOps pipeline on AWS
(OTA model updates, canary rollout, drift monitoring).

> **Status: week 1 / 12** — sensor pipeline. ADXL345 is read over SPI at 1600 Hz using the hardware FIFO
> and a watermark interrupt, buffered in PSRAM, streamed to the host and checked with an FFT.

## Hardware (per node)

ESP32-S3-DevKitC-1 **N16R8** · ADXL345 accelerometer (SPI) · 12 V 4-pin PWM fan

| ADXL345 | ESP32-S3 |   | Fan | ESP32-S3 |
| --- | --- | --- | --- | --- |
| VCC | 3V3 | | PWM (pin 4) | GPIO 4 *(week 2)* |
| CS | GPIO 10 | | Tach (pin 3) | GPIO 5, 10 kΩ pull-up to 3V3 *(week 2)* |
| SDA / MOSI | GPIO 11 | | +12 V / GND | 12 V adapter, common GND |
| SCL / SCLK | GPIO 12 | | | |
| SDO / MISO | GPIO 13 | | | |
| INT1 | GPIO 9 | | | |

## Repository layout

```
firmware/            ESP-IDF project (v5.4+)
  components/adxl345     SPI driver, FIFO stream mode, watermark IRQ
  components/sample_ring lock-free SPSC ring buffer (host-tested)
  main/                  sensor_task + stream_task
  partitions.csv         ota_0/ota_1 (3 MB) + model_a/model_b (512 KB) + storage
ml/collect/          serial_capture.py: labelled sessions in S3-style layout
ml/features/         spectrum.py (reference DSP), fft_check.py (sanity report + plot)
tests/               pytest + host C tests
docs/                weekly notes, ADRs, setup photos
```

## Quick start

```bash
# Firmware
cd firmware
idf.py set-target esp32s3
idf.py build flash monitor          # console at 921600 baud

# Host tools
python -m venv .venv && source .venv/bin/activate
pip install -r requirements.txt
python ml/collect/serial_capture.py --port /dev/ttyUSB0 --node node-01 --label normal --pwm 100 --rpm 2000 --seconds 60
python -m ml.features.fft_check data/raw/date=*/thing=node-01/label=normal/*.csv

# Tests
pytest -q
make -C tests/host run
```

## Design notes

See [`docs/adr/`](docs/adr) for architecture decision records and [`docs/week-01.md`](docs/week-01.md) for the bring-up log.

## Results

Filled in as measurements are taken on real hardware (model F1, latency, OTA time, drift detection time, AWS cost).

| Metric | Target | Measured |
| --- | --- | --- |
| Sample rate / dropped samples | 1600 Hz / 0 | |
| Feature + inference latency per window | < 20 ms | |
| Macro F1 (int8, held-out node) | ≥ 0.95 | |
