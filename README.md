# Smart Dashcam – camera hành trình tự lưu clip khi va chạm / phanh gấp

Raspberry Pi 4 + Camera v2 + MPU-6050 + GPS NEO-6M + RTC DS3231. Chương trình C (`dashcam`) chạy trên Pi:

- **Ghi vòng lặp**: 1080p30, **giờ · tốc độ · tọa độ in sẵn lên mọi khung** (giống dashcam thương mại),
  nén H.264 bằng **bộ mã hóa phần cứng**, chia đoạn 60 s, tự xóa đoạn cũ khi thẻ gần đầy.
- **Phát hiện sự kiện** bằng IMU 100 Hz:
  va chạm = vận tốc thay đổi **≥ 8 km/h trong 150 ms** (tiêu chuẩn hộp đen ô tô EDR, 49 CFR 563);
  phanh gấp = giảm tốc **≥ 0.45 g trong ≥ 300 ms** (Simons-Morton et al., 2012).
- **Clip sự kiện**: 15 s trước + 15 s sau (bộ đệm 18 s trong RAM), MP4 + đường đi **GPX**, xem được ~16 s sau sự kiện.
- **Clip browser**: trang web cổng 8000 – trạng thái, xem / tua / tải clip sự kiện và đoạn ghi vòng lặp.
- **Giờ đúng khi mất mạng** nhờ RTC DS3231.

Nhóm: Trần Trung Kiên, Dương Văn Kiên – môn Hệ thống nhúng đa phương tiện, ĐH Bách Khoa Hà Nội.

**Tài liệu:**
- [docs/HUONG-DAN-CHAY.md](docs/HUONG-DAN-CHAY.md) – làm từ đầu tới lúc chạy được (từng bước, có giải thích)
- [docs/GIAI-THICH-HE-THONG.md](docs/GIAI-THICH-HE-THONG.md) – pipeline và từng khối code

---

## Cấu trúc

```
CMakeLists.txt            build chương trình dashcam (cross-compile trên laptop)
cmake/                    toolchain cross-compile cho Pi (aarch64)
config/dashcam.ini        cấu hình DUY NHẤT (ngưỡng, video, GPS, web) – thiết bị và mô hình cùng đọc
src/
  main.c                  khởi tạo, các luồng, ghi dòng chữ OSD mỗi giây, trạng thái, dừng an toàn
  config.c                đọc dashcam.ini (thư viện inih)
  imu.c  detector.c       luồng MPU-6050 100 Hz -> phát hiện va chạm / phanh gấp (máy trạng thái)
  gps.c  telemetry.c      luồng GPS: NMEA qua UART (hoặc phát lại log) -> bản ghi 1 Hz
  recorder.c  h264.c      camera -> in chữ -> H.264 phần cứng -> segment; tách luồng H.264 thành khung
  ringbuf.c  eventclip.c  bộ đệm vòng 18 s -> clip 15 s trước + 15 s sau
  exporter.c              MP4 + GPX
  storage.c               xoay vòng loop/ (clip sự kiện không bao giờ bị xóa tự động)
  web.c                   máy chủ web nhúng (Mongoose)
  timeutil.c  proc.c      đồng hồ / RTC; chạy tiến trình con
web/                      giao diện clip browser (HTML/JS/CSS)
demo/route_demo.nmea      lộ trình GPS mẫu để demo trong phòng
scripts/setup_pi.sh       cấu hình Pi lần đầu (I²C, UART, RTC)
scripts/deploy.sh         cross-compile trên laptop + chép lên Pi
scripts/build_on_pi.sh    biên dịch ngay trên Pi (khi máy tính không phải Linux)
systemd/usb-power-off.service   tắt bộ điều khiển USB hỏng của Pi
third_party/              inih (BSD), mongoose (GPLv2)
models/                   UML (PlantUML), SystemC/TLM, Simulink/Stateflow + dữ liệu IMU
docs/                     hướng dẫn, giải thích, sơ đồ nối dây, báo cáo tuần
```

## Nối dây (rút điện trước khi cắm)

| Linh kiện | Chân linh kiện → chân Pi (số vật lý) |
|---|---|
| Camera v2 | cáp CSI vào cổng CAMERA |
| MPU-6050 | VCC→1 (3.3V), SDA→3, SCL→5, GND→9 – mũi tên trục X chỉ về phía trước xe |
| DS3231 | VCC→17 (3.3V), SDA→16 (GPIO23), SCL→18 (GPIO24), GND→20 |
| GPS NEO-6M | VCC→4 (5V), GND→6, **TX→10**, **RX→8** (nối chéo); anten đặt ngoài vỏ, hướng lên trời |
| Quạt 5V | đỏ→2, đen→14 |

Hình: `docs/wiring_fan.png`.

## Chạy nhanh (chi tiết: docs/HUONG-DAN-CHAY.md)

```bash
# laptop (Linux): biên dịch cho Pi + chép lên Pi
scripts/deploy.sh                       # hoặc: PI_IP=<ip> scripts/deploy.sh
# Pi
ssh pi@<ip>
cd ~/smart-dashcam && ./dashcam -c config/dashcam.ini      # Ctrl+C để dừng
```
Mở trên điện thoại / laptop (cùng mạng Wi-Fi): `http://<IP của Pi>:8000`.

Dữ liệu ở `~/dashcam_data/`: `loop/` (đoạn ghi), `events/` (clip `.mp4`, `.gpx`, `.json`), `gps/` (log NMEA),
`events.log` (mỗi sự kiện một dòng: giờ, loại, đỉnh g, ΔV).

## Chế độ demo trong phòng (sửa `config/dashcam.ini`, không cần biên dịch lại)

| Mục | Cài đặt |
|---|---|
| Lắc tay vừa phải cũng bắt được va chạm, đoạn ghi 10 s, giữ 10 đoạn | `[recording] demo_mode = 1` (ngưỡng 5 km/h) |
| Không có sóng GPS trong phòng | `[gps] replay = demo/route_demo.nmea` (hoặc log thật trong `~/dashcam_data/gps/`) |

## Mô hình hóa (`models/`)

| Công cụ | Chạy | Ghi chú |
|---|---|---|
| UML (PlantUML) | `bash models/uml/render.sh` | 9 sơ đồ -> `models/uml/out/` |
| SystemC/TLM | `make -C models/systemc run` / `real` | Camera, RingBuffer, EventClipWriter, SdCard (TLM), Exporter; gọi thẳng `src/detector.c` |
| Simulink/Stateflow | MATLAB: `cd models/simulink`, `build_event_detector`, `run_event_detector`, `sweep_thresholds` | cùng thuật toán, cùng file cấu hình |

## Giấy phép

Mã nguồn dùng Mongoose (GPLv2) nên toàn bộ chương trình phát hành theo GPLv2. inih: BSD-3-Clause.

---

## Báo cáo tuần 6 – Weekly report, week 6 (10/12 – 16/12/2026)

Team: Trần Trung Kiên (TK), Dương Văn Kiên (DK)

### 1. Summary

This week the whole device program was written in C and tested on the Raspberry Pi. It now does all three
work packages: loop recording with rotation, event detection with a 15-second pre/post buffer, and event
clips with time, speed and GPS position printed on the video. A web page on the Pi lets a phone or laptop
watch and download the clips. The code was also cleaned up into one simple product folder (no Python,
no test-only parts).

### 2. Hardware

- The NEO-6M GPS arrived and was connected to the UART. It sends valid NMEA sentences.
- All four parts work together: camera, MPU-6050, DS3231 and GPS. The supply voltage stayed normal during
  all tests (no under-voltage).

### 3. Event detection rule (based on published references)

- **Crash:** the speed change within 150 ms is at least **8 km/h** (US Event Data Recorder rule, 49 CFR Part 563).
  The speed change is the sum of the gravity-free acceleration samples in that window.
- **Harsh braking:** deceleration of at least **0.45 g** for at least 300 ms (Simons-Morton et al., 2012).
- **Gravity tracking:** when the device is still, the gravity estimate follows slow changes.
- **Indoor demo setting:** 5 km/h, chosen from a threshold sweep on our real recording
  (all shakes and taps detected, no false alarm).

### 4. Software (C, runs on the Pi)

One program with separate threads:

| Part | What it does |
|---|---|
| Recorder | Camera hardware H.264, 1080p 30 fps, cut into segments; restarts the camera process if it stops |
| Ring buffer | Keeps the last 18 s of video frames in RAM (15 s + keyframe gap + detection delay) |
| IMU + detector | 100 Hz sampling, crash / braking detection |
| Event clip writer | On an event: writes the buffered 15 s at once, keeps writing 15 s after, extends the clip if another event comes |
| GPS + telemetry | Reads NMEA, one record per second (time, speed, position, satellites); can replay a recorded GPS log for indoor demos |
| Exporter | MP4 that plays in a browser, text overlay (time, speed, position, event type), GPX track |
| Storage | Deletes the oldest segment when the card is nearly full; event clips are never deleted |
| Web | Clip browser: status cards, event clips and loop segments in two tabs; both can be played in the browser (segments are converted to MP4 on request, cached), seeked and downloaded |

### 5. Tests on the Raspberry Pi

| Test | Result |
|---|---|
| T8 GPS NMEA valid | **Pass** – valid RMC/GGA sentences indoors (no position indoors, as expected) |
| T10 Continuous recording | **Pass** – 30.0 frames/s, keyframe every 30 frames, no restart |
| T11 Rotation, event clips kept | **Pass** – demo mode keeps exactly 10 segments; clips are untouched |
| T12 Event clip has 15 s before | **Pass** – 15.05 s before and 15.01 s after the event (902 frames). Two events 7 s apart were merged into one 37.5 s clip (15.1 s before the first, 15 s after the second) |
| T13 MP4 with overlay | **Pass** – time, event type and GPS text visible on the real camera video |
| T14 Clip browser | **Pass** – works on a phone and a laptop browser (status, event clips and loop segments: play, seek, download). Playing a 60 s loop segment the first time takes 1.7 s on the Pi, then 0.6 s |
| T15 30-minute run | **Pass** – 29 min without interruption: average 29.99 frames/s (lowest 29.8 after start-up), 0 camera restarts, 0 errors, 0 false events while the device was still; program memory 25 MB, CPU temperature 31 °C, no under-voltage |

**Problem found and fixed:** while the overlay clip was being encoded at 1080p, loop recording dropped from
30 to about 26 frames/s (the CPU was busy decoding and drawing text). We measured four options on the Pi:

| Overlay export option | Loop recording during export | Export time (30 s clip) |
|---|---|---|
| 1080p (first version) | 25.6–26.1 frames/s | 28 s |
| 1080p, low priority, real-time input speed | 26.8–28.5 frames/s | 30 s |
| **720p, low priority, real-time input speed** | **29.8–30.2 frames/s** | **30 s** |
| Hardware decoding | 30.0 frames/s | 110 s |

We chose 720p: the loop recording keeps full 1080p 30 frames/s, and the overlay clip is ready about
45–60 s after the event (the plain clip can be watched after about 16 s).

### 6. Modeling

- **SystemC/TLM:** the model now follows the real program: Camera (30 fps, keyframe every second),
  RingBuffer (18 s), EventClipWriter (same state machine as the device), StorageManager (FIFO rotation),
  SdCard as a TLM target that serves one write at a time (segment and clip writes compete), and an Exporter
  whose timing comes from the Pi measurements. The detector inside the model is the device code itself.

  | Value | SystemC model | Measured on the Pi |
  |---|---|---|
  | Seconds before the event in the clip | 15.03–15.34 s (keyframe offset 0.03–0.34 s) | 15.05 s, 15.12 s |
  | Seconds after the event | 15.00–15.03 s | 15.01 s |
  | Plain MP4 ready after the event | 15.7 s | 15.7 s |
  | Overlay MP4 ready (30 s clip) | 45.7–46.1 s | – (37.5 s merged clip: 61.3 s; model formula gives 60.6 s) |
  | RAM used by the ring buffer | 18.1 MB | 18.0 MB |

- **UML:** diagrams updated for the final design (component, sequence of an event, storage activity,
  clip writer state machine).
- **Simulink/Stateflow:** rebuilt to follow the new detection rule (MATLAB Function block for the signal
  steps + Stateflow chart), reading the same configuration file.

### 7. Next week (week 7)

- Start automatically when power is plugged in; Pi Wi-Fi hotspot for the demo.
- Outdoor GPS test (time to first fix, satellites, speed) and a short outdoor recording with real events.
- Detection test with real shaking on the device (20 shakes/taps + 20 handling actions), final thresholds.
- Simulink/Stateflow runs in MATLAB (results and figures for the report).
- 1-hour run (CPU, RAM, temperature, dropped frames), sudden power-off test.
- Final report, slides, demo video.
