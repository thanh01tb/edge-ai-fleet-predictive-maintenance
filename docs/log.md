# Engineering log — Edge AI Fleet, node-01

Chronological notes: problems hit, how they were diagnosed, what fixed them, and the numbers measured.
Source material for the "Challenges" section of the README.

---

## Hardware and toolchain (as of 2026-12-24)

| Item | Detail |
| --- | --- |
| MCU board | ESP32-S3 N16R8 (clone DevKitC layout), chip rev v0.2, 16 MB flash (Boya), 8 MB octal PSRAM (AP, gen 3) |
| USB-UART bridge on board | FTDI FT232R (not CP2102/CH343 as on the official DevKitC) |
| Accelerometer | ADXL345 breakout "HW-014", 10 pins (5V, 3V3, GND, VS, CS / SCL, SDA, SDO, INT2, INT1) |
| SPI mode | **3-wire** (see ADR-0001) |
| Fan (week 1 tests) | SUNVN YD8025HSL, 80×80×25 mm, 12 V 0.25 A, 3000 RPM, 2-wire (no PWM/Tach) |
| Fan (from week 2) | 80 mm 12 V 4-wire: red +12 V, black GND, yellow PG (Tach), blue PWM — colours differ from the usual PC-fan scheme |
| Toolchain | ESP-IDF v5.5.6 installed with EIM at `C:\esp\v5.5.6`; VS Code ESP-IDF extension v2.3.0; esp-dsp via component manager |

### Wiring (node-01)

| ADXL345 | ESP32-S3 |
| --- | --- |
| 3V3 | 3V3 |
| GND | GND |
| CS | GPIO 10 |
| SDA (bidirectional data in 3-wire mode) | GPIO 11 |
| SCL | GPIO 12 |
| INT1 | GPIO 9 |
| SDO | **not connected** (tied to GND on the breakout) |

---

## 2026-12-18 — Toolchain and board bring-up

### VS Code extension: `command 'espIdf.…' not found`
- **Symptom:** every ESP-IDF command (Open ESP-IDF Terminal, Select Current ESP-IDF Version, Open Installation Manager) failed with "command not found".
- **Cause:** the extension only activates when the opened folder is an ESP-IDF project. The repo root was open; the project lives two levels down in `project/firmware`.
- **Fix:** open `project/firmware` as the VS Code folder. A second VS Code window is used for the Python side (repo root).
- Extension v2.x replaced the old "Configure ESP-IDF extension" wizard with EIM; ESP-IDF v5.5.6 was already installed by EIM.
- CMake Tools popped up "Select a Kit" on the same project → dismissed and disabled for this workspace (ESP-IDF brings its own toolchain).
- Two terminals: `(venv)` = ESP-IDF environment (`idf.py`), `(.venv)` = project Python environment (capture/analysis scripts). `idf.py` is not found in the second one.

### No COM port
- **Symptom:** nothing under *Ports (COM & LPT)*.
- **Cause 1:** charge-only USB-C cable. **Cause 2:** board uses an FT232R, Windows showed "FT232R USB UART — Code 28, driver not installed".
- **Fix:** data cable; FTDI driver (bus driver + VCP, v2.12.36.20). Board appears as COM3.

### First boot (no sensor)
- 16 MB flash, 8 MB PSRAM found and memory test OK, all 5 partitions present (ota_0, ota_1, model_a, model_b, storage).
- `DEVID = 0x00` from the ADXL345 driver — expected, sensor not wired yet.

### Transient boot loop after wiring the sensor
- **Symptom:** chip reset repeatedly right after `cpu_start: Multicore app`.
- After unplugging and re-plugging, boot was normal again. Most likely a loose jumper / momentary short while wiring. Not reproduced since.
- Reminder: GPIO 33–37 are used by the octal PSRAM on N16R8 — never wire anything there.

### Fan choice
- The SUNVN fan is 2-wire: fine for week 1 (runs at 100 %), unusable for PWM speed control and Tach. Switched to 4-wire 80 mm fans; all nodes must use the same fan model.
- PG/Tach output is open-collector: pull up to **3.3 V**, never to 12 V.

---

## 2026-12-18 → 21 — ADXL345 reads DEVID 0x00 over 4-wire SPI

### Wiring test
Wrote a standalone ESP-IDF project (`wiring_test`) that checks each wire separately using the ADXL345's I²C mode:

| Check | Result |
| --- | --- |
| Power, GND, SDA (11), SCL (12) | OK — device answers at I²C address 0x53 |
| DEVID over I²C | OK — 0xE5 (chip is alive) |
| CS (10) | OK — device disappears from I²C when CS is driven low |
| INT1 (9) | OK — reads low |
| SDO (13) | **FAIL** — address stays 0x53 even with SDO driven high |

Conclusion at the time: the SDO path was unusable. (See 2026-12-24 for the final explanation.)

### 3-wire SPI mode (Kconfig switch)
Added `Edge AI node → ADXL345 SPI wiring` (4-wire / 3-wire). In 3-wire mode the ESP32 SPI device is half-duplex with `SPI_DEVICE_3WIRE`, MISO = -1, and the driver writes `DATA_FORMAT.SPI = 1` (0x40) before the first read. Bugs met on the way:

1. **menuconfig not saved** → firmware still ran the 4-wire branch. Spotted because the error text was the 4-wire message and the binary grew by only 8 bytes.
   *Lesson:* log which `#ifdef` branch is active at startup.
2. **Typo `REG_POWER_FORMAT`** only surfaced once 3-wire was actually enabled — the code inside the disabled `#if` branch had never been compiled.
   *Lesson:* build every configuration, not just the default one.
3. **Read-back = 0xFF after DEVID was found.** `adxl345_start_stream()` rewrote DATA_FORMAT as 0x09 without the SPI bit, which put the sensor back into 4-wire mode; it then answered on SDO while the ESP32 listened on SDA (pulled up on the breakout → 0xFF). The driver's hint "MOSI not connected" was misleading.
   *Fix:* OR the mode bit into every DATA_FORMAT write; check read-back with mask 0x4B. DATA_FORMAT now reads **0x49**.

Result: `ADXL345 found (DEVID 0xE5)`, streaming.

---

## 2026-12-21 — Streaming quality

### 5-minute soak test (raw streaming off)
- `ring_overflow=0 fifo_full=0 spi_err=0 irq_timeout=0` for > 5 min; heap and PSRAM free constant (no leak).
- **Sample rate ≈ 1556–1560 Hz, not 1600 (−2.5 %).** No samples are lost (sensor- and ESP-side counters are 0), so this is the ADXL345's internal oscillator. The ESP32's 40 MHz crystal is the accurate clock.
  *Consequence:* always use the measured fs. Assuming 1600 Hz would shift every frequency up by 2.5 % (50 Hz → 51.3 Hz). The capture script stores `fs_host_estimate_hz` in the session metadata and `fft_check` uses it.
- Rate readings jump in ~8 Hz steps because samples arrive in 16-sample blocks counted over 2 s.
- |a| at rest 1.02–1.06 g depending on orientation (per-axis offset of the breakout). Does not affect vibration spectra (offset is DC). A 6-position calibration can fix it later if needed.
- At 1600 Hz ODR every raw value is even: the datasheet states the LSB is always 0 at 1600/3200 Hz.

### Lost samples on the USB link
- First capture: `0 samples` → raw streaming was still disabled in menuconfig.
- Second capture: `missing=153 (0.33 %) gaps=54 bad_lines=8`, with truncated lines on the console. Firmware counters were all 0 → loss happened between the ESP32 and the PC.
- Bandwidth was not the issue: ~1556 lines/s × ~22 B ≈ 34 kB/s vs ~92 kB/s for 921600 baud (≈ 37 % used).
- **Cause:** FT232R latency timer (16 ms by default) with a small on-chip buffer: 34 kB/s × 16 ms ≈ 550 B per USB poll overflows it.
- **Fix:** Device Manager → COM3 → Port Settings → Advanced → Latency Timer = **1 ms**, USB transfer sizes = 4096. Result: `missing=0 gaps=0 bad_lines=0` (46 721 samples / 30 s, fs ≈ 1558 Hz).
- Bad sessions deleted from `data/raw` so they never reach the dataset.

### desk_still spectrum
| Metric | Value |
| --- | --- |
| gravity_norm | 1.0105 g |
| noise std (x / y / z) | 12.0 / 12.6 / 19.7 mg |
| FFT resolution | 1.521 Hz (= 1558 / 1024) |

The noise level is normal for 1600 Hz ODR (~800 Hz bandwidth); the z axis is noisier than x/y, as in the datasheet. The week-1 guide's "a few mg" figure was too optimistic.

### Artifact at multiples of fs/16
- desk_still showed a comb of peaks at 97.4, 194.8, 292.2, 389.5, 486.9, 584.3, 681.7 Hz = k × 1558/16. 16 = FIFO watermark.
- **Experiment:** watermark 16 → 20. The comb moved to k × 77.6 Hz (clearest on z) ⇒ caused by reading the FIFO in blocks, not real vibration. Amplitude 2–3.5 mg.
- Kept watermark = 16 (10.3 ms of FIFO headroom vs 7.7 ms at 20). 97.4 Hz sits close to 2× rotation frequency at full speed (100 Hz), so it must be handled.
- **2026-12-24:** visible in the time domain too — one glitch sample every 16 samples (e.g. seq 12593 and 12609: z jumps ≈ +48 LSB, x ≈ +20 LSB).
- Small, unexplained peaks at ~97 Hz on x/y and a few low-frequency peaks (10–14, 56–59 Hz) — probably environment; not followed up.

---

## 2026-12-24 — New modules: SDO is tied to GND

- The second ADXL345 breakout failed the SDO check exactly like the first one.
- 4-wire SPI with the **original, unmodified driver** read DEVID 0x00 with MISO on GPIO 13 **and** on GPIO 14, on both modules. 3-wire SPI (no SDO) works.
- Over I²C the device always answers at 0x53 (SDO low), even when the ESP32 drives SDO high.
- **Conclusion:** the breakout ties SDO to GND to fix its I²C address, so 4-wire SPI cannot work on it. Not yet confirmed with a multimeter (SDO↔GND continuity).
- **Decision (ADR-0001):** 3-wire SPI is the main mode for all three nodes. Same 1600 Hz ODR, zero sample loss, one wire fewer. 4-wire is kept behind the Kconfig option. Default set in both `Kconfig.projbuild` and `sdkconfig.defaults`.

Things that cost time while getting there:
- **The RST button resets the ESP32, not the sensor.** The ADXL345 keeps its registers (including the 3-wire bit and FIFO/interrupt setup) until power is removed. Unplug USB when switching modes.
- Running `wiring_test` right after the main firmware gave a false INT1 failure: the FIFO from the previous program was full and held INT1 high. The I²C SDO check is not a reliable test on its own; the main firmware over SPI is the real test.
- `git stash` / `stash pop` brought back a broken `components/adxl345/CMakeLists.txt` with an empty `SRCS`, giving linker errors (`undefined reference to adxl345_init …`). Then a typo `adxl1334.c`. CMake reported "Cannot find source file".

---

## 2026-12-24 — Week 2, part A: on-chip spectrum

### A1 — esp-dsp
- `idf.py add-dependency "espressif/esp-dsp"`; `dsps_fft2r_init_fc32(NULL, 1024)` returns ESP_OK.
- A log printed with `%d` instead of `%s` showed `1006767960` = 0x3C020F58, the address of the string in flash.

### A2 — `main/spectrum.c`, matching `ml/features/spectrum.py`
Per frame and axis: subtract frame mean → symmetric Hann `0.5·(1 − cos(2πn/(N−1)))` → complex FFT (esp-dsp) + bit reversal → `amp[k] = 2·|X[k]| / Σw`, k = 0…511.
- The window is computed by hand, not with the library helper, so it is guaranteed to use N−1 like the Python reference.

Sine test (1.0 g DC + 0.1 g at bin 33):

| Bin | Value | Expected |
| --- | --- | --- |
| 0 | 0.00000 | 0 (DC removed) |
| 32 / 34 | 0.05007 | ≈ 0.05 — 0.05007 rather than 0.05000 is the signature of the *symmetric* Hann |
| 33 | 0.10000 | 0.1 |
| 100 | 0.00000 | 0 |

Time: ~1.02 ms per frame per axis (first call, 240 MHz) → ~3 ms for 3 axes every 329 ms hop ≈ 1 % CPU.

### A3 — golden-vector test vs Python
- `ml/features/make_golden.py` writes `firmware/main/golden_spectrum.h`: a 1024-sample frame (1 g DC + 20 mg at 50 Hz + 8 mg at 250 Hz + 3 mg at 97.4 Hz, all off-bin) and the reference spectrum from `spectrum.py`. Values are written with `%.9e` (full float32 precision); the reference is computed from the float32-rounded input so both sides see identical data.
- Off-bin peak: 50 Hz lands at bin 32.86 → peak 19.758 mg instead of 20 mg (≈ 1.2 % scalloping loss). Features should sum a few bins around a peak rather than rely on one bin.

Problems found:
1. **False PASS with `max_err = 0`.** `golden_amp` (512 values) was passed as the input to a function that reads 1024 → read past the end of the array → NaN in the frame → every bin NaN. Every comparison with NaN is false, so `err > max_err` never fired and the test "passed".
   *Fix:* pass `golden_x`; compare with `if (isnan(err) || err > max_err)`.
2. Passing `test_x` (the A2 sine) by mistake → the test correctly reported FAIL (chip bin 33 = 0.1 vs 0.0198).

**Final result: PASS, max error 1.2e-6 g (bin 0), relative to peak 6.1e-5** — 16× under the 1e-3 target. Bin 33: chip 1.975829899e-02 vs Python 1.975829341e-02. The residual is at bin 0: the float32 mean over 1024 values ≈ 1 g is slightly off.

**Mutation test:** removing the factor 2 gave rel = 0.500 → FAIL, so the test does catch real errors.

**double is slow on the ESP32-S3:** the FPU is single-precision only, so `double` is software-emulated. The frame took ~2.5 ms instead of ~1.0 ms during the mutation-test build (most likely the mean switched to `double` at the same time). Keep `float` in DSP code; to improve the mean, subtract the first sample before accumulating.

---

## Open items

- [ ] Confirm SDO↔GND on the breakout with a multimeter (for ADR-0001).
- [ ] Remove the fs/16 glitch: 100 nF decoupling at the sensor, lower SPI clock, check where in the 16-sample block the bad sample falls. Must be fixed before collecting training data.
- [ ] Check `PIN_ADXL_MISO` is back to 13 (was 14 for a test; unused in 3-wire mode).
- [ ] Week 1 step 5: mount the sensor on the fan frame (M3 screw), photo to `docs/setup/node-01.jpg`, `normal` session at 100 % (waiting for a DC jack → screw-terminal adapter).
- [ ] Week 2 A4: run the spectrum continuously in `dsp_task` on live data, using the measured fs.
- [ ] Week 2 part B: PWM 25 kHz (LEDC) + pulse counting (PCNT), self-test with a PWM→PCNT jumper.
- [ ] Week 2 part C: real fan, RPM from Tach at 30/50/75/100 %, compare with the FFT peak.
- [ ] Optional: real-FFT trick (N/2 complex FFT) to roughly halve DSP time.
