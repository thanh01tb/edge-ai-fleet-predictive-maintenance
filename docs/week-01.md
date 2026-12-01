# Tuần 1 — Nền tảng thiết bị (phần 1/2)

Giai đoạn 1 trong mô tả dự án ("ESP-IDF, đọc ADXL345 qua SPI + FIFO, PWM/Tach quạt, FFT trên chip") được chia làm 2 tuần:

| Tuần | Nội dung | Kết quả kiểm chứng |
| --- | --- | --- |
| **1 (tuần này)** | Môi trường ESP-IDF, repo, bảng phân vùng, driver ADXL345 SPI + FIFO + ngắt, ring buffer trong PSRAM, stream dữ liệu thô về máy tính, FFT bằng Python | Đọc ổn định 1600 Hz không mất mẫu; khi quạt chạy, phổ có đỉnh gần RPM/60 theo thông số quạt |
| 2 | PWM 25 kHz (LEDC), đếm Tach (PCNT), FFT trên chip bằng ESP-DSP, so khớp với bản Python | Đỉnh FFT trên chip trùng RPM/60 đo từ Tach; sai lệch so với Python < 1e-3 |

Ngân sách: ~10–12 giờ.

---

## 0. Mua linh kiện (nếu chưa có) — ~1 giờ

Mua theo bảng ở mục 5 của mô tả dự án. Tuần này **chỉ cần 1 node** để làm việc: 1 ESP32-S3 N16R8, 1 ADXL345, 1 quạt 12V 4 chân, adapter 12V, cáp USB-C có dữ liệu, breadboard + dây. Mua luôn đủ 3 node để tuần sau không phải chờ hàng.

Kiểm tra khi nhận hàng:

- Chip trên module ghi **N16R8** (log khởi động sẽ báo PSRAM 8 MB, xem bước 2).
- Module ADXL345 có **8 chân** (GND, VCC, CS, INT1, INT2, SDO, SDA, SCL).
- Quạt có **4 dây** (thường: đen GND, vàng +12V, xanh lá Tach, xanh dương PWM; xem nhãn quạt vì có hãng khác màu).

## 1. Cài ESP-IDF — ~1,5 giờ

Dùng ESP-IDF **v5.4.x hoặc mới hơn trong nhánh 5.x** (project dùng component `esp_driver_spi`/`esp_driver_gpio`, có từ v5.3). Kiểm tra trang release của Espressif để chọn bản ổn định mới nhất.

Cách dễ nhất: extension **ESP-IDF cho VS Code** (Express install). Hoặc bằng dòng lệnh (Linux/macOS):

```bash
mkdir -p ~/esp && cd ~/esp
git clone -b v5.4.1 --recursive https://github.com/espressif/esp-idf.git
cd esp-idf && ./install.sh esp32s3
. ./export.sh          # chạy lại mỗi khi mở terminal mới
```

Windows: dùng ESP-IDF Tools Installer, mở "ESP-IDF PowerShell".

Thử nhanh:

```bash
cp -r $IDF_PATH/examples/get-started/hello_world ~/hello && cd ~/hello
idf.py set-target esp32s3 && idf.py build flash monitor   # Ctrl+] để thoát
```

**Cổng USB:** DevKitC-1 có 2 cổng. Dùng cổng ghi **UART** (qua chip USB-UART) cho tuần này, vì firmware xuất dữ liệu ở 921600 baud trên UART0. Trên Linux là `/dev/ttyUSB0` hoặc `/dev/ttyACM0`; trên Windows là `COMx`. Nếu Linux báo "permission denied": `sudo usermod -aG dialout $USER` rồi đăng xuất/đăng nhập lại.

## 2. Build và nạp firmware của repo (chưa nối cảm biến) — ~0,5 giờ

```bash
cd edge-ai-fleet/firmware
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Log mong đợi (chưa nối cảm biến nên sẽ dừng ở bước ADXL345, đúng như dự kiến):

```
I (..) node: PSRAM: 8388608 bytes
I (..) node: partition ota_0    @0x020000 size 3072 KB
I (..) node: partition ota_1    @0x320000 size 3072 KB
I (..) node: partition model_a  @0x620000 size 512 KB
I (..) node: partition model_b  @0x6a0000 size 512 KB
I (..) node: partition storage  @0x720000 size 9088 KB
E (..) adxl345: DEVID = 0x00, expected 0xE5 ...
```

Nếu PSRAM báo 0 hoặc khởi động lại liên tục: board không phải N16R8, hoặc `sdkconfig` cũ đè lên `sdkconfig.defaults` → xóa file `sdkconfig` và thư mục `build/`, build lại.

## 3. Nối ADXL345 — ~1 giờ

**Rút USB trước khi nối dây.**

| ADXL345 | ESP32-S3 |
| --- | --- |
| VCC | 3V3 (**không** cấp 5V) |
| GND | GND |
| CS | GPIO 10 |
| SDA (= MOSI) | GPIO 11 |
| SCL (= SCLK) | GPIO 12 |
| SDO (= MISO) | GPIO 13 |
| INT1 | GPIO 9 |
| INT2 | để trống |

Lưu ý: tên chân trên module in theo kiểu I2C, nhưng ở chế độ SPI thì SDA là MOSI, SDO là MISO. Không dùng GPIO 26–37 (flash/PSRAM octal).

Cắm lại USB, chạy `idf.py monitor`. Mong đợi:

```
I (..) adxl345: ADXL345 found (DEVID 0xE5) @ 5000000 Hz SPI
I (..) adxl345: BW_RATE=0x0E DATA_FORMAT=0x09 FIFO_CTL=0x90
I (..) node: streaming at 1600 Hz
D,0,3,-5,256
D,1,2,-4,257
...
I (..) node: rate=1600.4 Hz |a|=1.002 g ring=0 ring_overflow=0 fifo_full=0 spi_err=0 irq_timeout=0 ...
```

| Triệu chứng | Nguyên nhân thường gặp |
| --- | --- |
| DEVID = 0x00 hoặc 0xFF | Chưa cấp nguồn, nối sai SDO/MISO, thiếu GND chung |
| DEVID sai giá trị khác | Dây dài/lỏng → giảm SPI xuống 2 MHz trong `idf.py menuconfig` → Edge AI node |
| "Register read-back mismatch" | SDA (MOSI) chưa nối: ghi không vào nhưng đọc vẫn được |
| `irq_timeout` tăng đều ~20/giây | INT1 chưa nối hoặc nối nhầm chân; dữ liệu vẫn chạy nhờ timeout 50 ms nhưng không đúng thiết kế |
| `fifo_full` > 0 | Task bị chặn quá 20 ms → mất mẫu phía cảm biến |
| \|a\| khác xa 1,0 g khi để yên | Sai DATA_FORMAT (range/full-res) |

## 4. Thu phiên đầu tiên bằng Python — ~1 giờ

Thoát `idf.py monitor` trước (chỉ một chương trình được mở cổng serial).

```bash
cd edge-ai-fleet
python -m venv .venv && source .venv/bin/activate
pip install -r requirements.txt

# Phiên 1: cảm biến nằm yên trên bàn
python ml/collect/serial_capture.py --port /dev/ttyUSB0 --node node-01 \
    --label desk_still --seconds 30 --note "loose on desk, z up"

python -m ml.features.fft_check data/raw/date=*/thing=node-01/label=desk_still/*.csv
```

Kiểm tra trong báo cáo:

- `gravity_norm_g` ≈ 1,00 (0,95–1,05 là ổn; module rẻ có sai số offset vài chục mg).
- `std_mg` cỡ vài mg mỗi trục (nhiễu nền của ADXL345 ở 1600 Hz).
- Script capture báo `missing=0` hoặc rất nhỏ. Nếu mất nhiều: xem `ring_overflow` trong log firmware.

Thử gõ nhẹ lên bàn vài lần trong lúc thu: phổ sẽ dâng lên dải rộng, còn tín hiệu theo thời gian có các xung — xác nhận cảm biến phản ứng đúng.

## 5. Lắp cảm biến lên quạt và thu phiên có quạt quay — ~2 giờ

1. Bắt ADXL345 vào **khung quạt** (lỗ bắt ốc ở góc) bằng ốc M2/M3 hoặc keo cứng. Không dùng băng keo hai mặt mềm: lớp đệm mềm lọc mất rung tần số cao.
2. Đặt quạt cố định trên đế gỗ/mica, không để nằm tự do trên bàn.
3. **Chụp ảnh vị trí lắp và hướng trục** (x/y/z in trên module) → lưu vào `docs/setup/node-01.jpg`. Mọi node sau phải lắp giống hệt.
4. Tuần này chưa điều khiển PWM: để **chân PWM của quạt không nối** → quạt 4 chân sẽ chạy 100% tốc độ. Cấp 12V từ adapter, **nối GND adapter chung với GND ESP32**. Chân Tach để trống (tuần 2 mới dùng).
5. Tra RPM danh định của quạt trên nhãn hoặc datasheet (ví dụ 2000 RPM → f_quay = 33,3 Hz).

```bash
python ml/collect/serial_capture.py --port /dev/ttyUSB0 --node node-01 \
    --label normal --pwm 100 --rpm 2000 --seconds 60 \
    --note "fan frame, M3 screw, x radial, PWM pin floating"

python -m ml.features.fft_check data/raw/date=*/thing=node-01/label=normal/*.csv
```

Mong đợi: `f_rot_check: PASS` và có đỉnh gần `f_rot_hz`, thường kèm đỉnh ở 2×, 3× f_quay và một đỉnh ở **số cánh × f_quay** (tần số cánh quạt, blade-pass frequency). Mở file `*_spectrum.png` để xem.

Vì RPM danh định chỉ gần đúng (±10%), tuần này chấp nhận lệch ~5%. Tuần 2 đo RPM thật từ Tach thì kiểm tra chặt hơn.

**Thí nghiệm nhỏ (tùy chọn, rất đáng làm):** dán 1 g đất nặn lên một cánh rồi thu lại 60 giây. Đỉnh ở 1× f_quay phải cao lên rõ rệt — đó chính là dấu hiệu `imbalance` mà mô hình sẽ học sau này.

## 6. Commit và ghi chép — ~1 giờ

```bash
git add -A && git commit -m "week 1: ADXL345 SPI/FIFO streaming, ring buffer, capture + FFT check"
```

Tạo repo trên GitHub và push. Thư mục `data/` đã nằm trong `.gitignore` (dữ liệu sẽ lên S3 ở giai đoạn 2).

Ghi vào `docs/log.md` (dùng lại cho mục "Challenges" trong README):

- Lỗi đã gặp và cách sửa.
- Số đo: rate thực tế, \|a\| khi đứng yên, nhiễu nền (mg), tần số đỉnh đo được so với RPM/60.

## Checklist hoàn thành tuần 1

- [ ] ESP-IDF build/flash được, log báo PSRAM 8 MB và đủ 5 phân vùng
- [ ] DEVID = 0xE5, đọc lại thanh ghi khớp
- [ ] `rate` ≈ 1600 Hz, `ring_overflow`, `fifo_full`, `spi_err` đều = 0 sau 5 phút chạy
- [ ] Phiên `desk_still`: \|a\| ≈ 1 g, nhiễu vài mg
- [ ] Cảm biến bắt chắc vào khung quạt, có ảnh lắp đặt
- [ ] Phiên `normal` 100%: có đỉnh gần RPM/60 (`f_rot_check: PASS`)
- [ ] `make -C tests/host run` và `pytest -q` pass
- [ ] Code đã push lên GitHub

## Kiến thức nền nên đọc trong tuần (~2 giờ)

- Datasheet ADXL345: mục *SPI*, *FIFO*, bảng thanh ghi (0x2C, 0x2D, 0x31, 0x38, 0x39). Hiểu vì sao phải đợi ≥ 5 µs giữa hai lần đọc FIFO.
- ESP-IDF Programming Guide: *SPI Master Driver*, *GPIO & interrupt*, *Partition Tables*, *External RAM (PSRAM)*.
- FreeRTOS: task notification (nhanh hơn semaphore cho mẫu ISR → task).
- Vì sao cần cửa sổ Hann: rò rỉ phổ (spectral leakage) khi tần số không rơi đúng bin.

## Tại sao thiết kế như vậy (để trả lời phỏng vấn)

| Quyết định | Lý do |
| --- | --- |
| FIFO + ngắt watermark thay vì đọc từng mẫu | 1600 Hz đọc từng mẫu = 1600 lần đánh thức CPU/giây; FIFO 16 mẫu chỉ ~100 lần/giây và chịu được độ trễ tới 20 ms |
| Timeout 50 ms khi chờ ngắt | Nếu lỡ một cạnh lên, INT1 giữ mức cao mãi và không có cạnh mới → task treo. Timeout giúp tự phục hồi và đếm được sự cố |
| Ring buffer SPSC không khóa | Một task ghi, một task đọc: không cần mutex, không có đảo ưu tiên; có test đa luồng trên máy tính |
| Ring buffer trong PSRAM | SRAM nội (~512 KB) cần dành cho TLS + TFLite Micro ở các tuần sau |
| sensor_task ghim core 1, ưu tiên cao nhất | Wi-Fi/TLS chạy trên core 0 sẽ không làm trễ việc đọc cảm biến |
| Dữ liệu thô lưu dạng số nguyên LSB + metadata | Không mất thông tin; hệ số 3,9 mg/LSB nằm trong metadata, đổi được về sau |
| Đường dẫn lưu theo `date=/thing=/label=` | Giống hệt layout S3 → Athena/Glue đọc được ngay ở giai đoạn 2 |
