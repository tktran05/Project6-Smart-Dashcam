# Giải thích hệ thống Smart Dashcam – pipeline và từng khối code

Tài liệu này giúp hiểu **dữ liệu chạy như thế nào** từ cảm biến tới video trên điện thoại, và **mỗi file
code làm gì**. Đọc theo thứ tự: phần 1 (bức tranh tổng) → phần 2 (đi theo một sự kiện) → phần 3 (từng file).

---

## 1. Bức tranh tổng

### 1.1. Phần cứng

```
                 ┌──────────────────────── Raspberry Pi 4 ────────────────────────┐
 Camera v2 ─CSI─►│ ISP + bộ mã hóa H.264 PHẦN CỨNG (trong chip VideoCore VI)       │
 MPU-6050 ─I²C1─►│ CPU 4 nhân ARM: chạy chương trình "dashcam" (C)                 │──► microSD 64 GB
 DS3231   ─I²C2─►│ Đồng hồ hệ thống (/dev/rtc0) – giữ giờ khi mất điện             │
 GPS NEO-6M─UART►│ /dev/serial0, 9600 baud, câu NMEA mỗi giây                      │◄─► Wi-Fi ◄─► điện thoại
                 └──────────────────────────────────────────────────────────────────┘
```

| Linh kiện | Đo / làm gì | Nối vào Pi |
|---|---|---|
| Camera v2 (IMX219) | quay hình | cáp CSI |
| MPU-6050 | gia tốc 3 trục (±8 g), 100 lần/giây | I²C bus 1 (pin 3, 5) |
| DS3231 | đồng hồ có pin riêng | I²C bus thứ hai (pin 16, 18) |
| NEO-6M | giờ UTC, vị trí, tốc độ, số vệ tinh | UART (pin 8, 10) |

### 1.2. Một chương trình, nhiều luồng chạy song song

Chương trình `dashcam` là **một tiến trình**, bên trong có **7 luồng** (thread) chạy cùng lúc, mỗi luồng một
việc. Nó điều khiển **3 chương trình con** nối thành chuỗi: `rpicam-vid` (camera) → `ffmpeg` (in chữ + nén)
→ và một `ffmpeg` khác (cắt thành file đoạn ghi).

```
 rpicam-vid ──ảnh thô YUV 1080p30──► ffmpeg OSD: vẽ dòng chữ đọc từ osd.txt ──► h264_v4l2m2m (nén PHẦN CỨNG)
                                              ▲ main.c ghi osd.txt mỗi giây         │ luồng H.264 (đã có chữ)
                                              │ "ngày giờ | km/h | tọa độ | vệ tinh" ▼
 ┌───────────── luồng RECORDER (recorder.c) ───────────────────────────────────────────┐
 │  ① chép nguyên luồng ──► ffmpeg -f segment ──► loop/seg_YYYYmmdd_HHMMSS.ts  (ghi vòng lặp)
 │  ② tách thành từng khung (h264.c) ──► RINGBUF (ringbuf.c): 18 s khung gần nhất trong RAM
 └─────────────────────────────────────────────────────────────────────────────────────┘
                                                    ▲ đọc khung
 MPU-6050 ──► luồng IMU (imu.c, 100 Hz) ──► detector.c ──sự kiện──► luồng EVENTCLIP (eventclip.c)
                                                                     │ ghi 15 s trước + 15 s sau
 GPS ──► luồng GPS (gps.c) ──► TELEMETRY (1 bản ghi/giây) ──────────► exporter.c: MP4 + GPX
            │                                                           ▼
            └──► (tốc độ, tọa độ cho osd.txt)               events/evt_*.mp4 .gpx .json
 luồng STORAGE (storage.c): mỗi 5 s, thẻ gần đầy → xóa đoạn ghi cũ nhất
 luồng WEB (web.c, cổng 8000): trạng thái + danh sách clip + phát video ◄──────── điện thoại
 luồng MAIN (main.c): khởi động tất cả, ghi osd.txt mỗi giây, in trạng thái mỗi 5 s, dừng gọn khi Ctrl+C / mất SSH
```

### 1.3. Hai loại video

| | Ghi vòng lặp (segment) | Clip sự kiện |
|---|---|---|
| Nằm ở | `~/dashcam_data/loop/seg_*.ts` | `~/dashcam_data/events/evt_*.mp4` |
| Khi nào | liên tục, mỗi file 60 s (demo: 10 s) | khi có va chạm / phanh gấp |
| Độ dài | 60 s | 15 s trước + 15 s sau (dài hơn nếu gộp nhiều sự kiện) |
| Có bị xóa | có – thẻ trống < 15 % thì xóa file cũ nhất | **không bao giờ** tự xóa |
| Chữ trên hình | **có** (in sẵn lúc quay) | **có** (cắt ra từ cùng luồng đã có chữ) |
| Định dạng | `.ts` (chịu được mất điện; web đổi sang MP4 khi bấm Xem) | `.mp4` + `.gpx` + `.json` |

### 1.4. Vì sao in chữ TRƯỚC khi nén (cách của dashcam thương mại)

- Dashcam thương mại vẽ giờ/tốc độ lên ảnh **trước bộ mã hóa** → mọi đoạn ghi đều có chữ, không phải xử lý lại.
- Pi không có khối vẽ chữ phần cứng, nên dùng `ffmpeg drawtext` trên CPU, đặt **giữa camera và bộ mã hóa
  phần cứng**. Không cần giải mã video nên rẻ.
- Đo trên Pi (5 phút mỗi phương án): 1080p có chữ dùng **17 % CPU**, giữ **99.8 % khung**, CPU **≤ 41 °C**
  (có quạt). 720p dùng 9 %. → chọn **1080p**.
- Lợi ích thêm: clip sự kiện chỉ việc **cắt + chép** (không nén lại) → xem được sau ~16 s.

### 1.5. Hai loại đồng hồ trong code

- **Đồng hồ monotonic** (`mono_now()`): đếm giây từ lúc bật máy, **không bao giờ nhảy lùi**. Dùng để
  đồng bộ nội bộ: mốc thời gian của khung video, mẫu IMU, bản ghi GPS **cùng một hệ** → biết khung nào
  ứng với lúc va chạm.
- **Giờ thực** (`time()`): giờ đồng hồ treo tường, lấy từ RTC lúc khởi động và từ Internet khi có mạng.
  Dùng cho **tên file** và **chữ in trên video**.

---

## 2. Đi theo một sự kiện va chạm (từ đầu tới cuối)

Giả sử lúc 21:40:05 hộp bị va mạnh.

1. **Liên tục từ trước đó:** camera xuất ảnh thô → ffmpeg vẽ dòng chữ (giờ, tốc độ, tọa độ) → nén 1080p30
   bằng phần cứng → `recorder.c` vừa chép ra file đoạn ghi, vừa tách từng khung bỏ vào **bộ đệm vòng**
   (luôn có 18 s video gần nhất trong RAM, ~18 MB).
2. **Mỗi 10 ms:** luồng IMU đọc gia tốc → `detector_update()`:
   - trừ trọng lực → gia tốc động `a_dyn`;
   - cộng dồn 15 mẫu gần nhất (150 ms) → **ΔV** (độ thay đổi vận tốc);
   - ΔV ≥ 8 km/h → **sự kiện crash** (độ trễ phát hiện 0–30 ms).
3. **Ngay lập tức:** ghi một dòng vào `events.log`, đưa sự kiện vào hàng đợi của luồng EVENTCLIP.
4. **DUMPING_PRE:** EVENTCLIP tìm **keyframe** gần nhất trước (21:40:05 − 15 s) trong bộ đệm, ghi **ngay**
   toàn bộ khung từ đó tới hiện tại ra `evt_20261217_214005_crash.h264`.
   (Phải bắt đầu ở keyframe vì khung thường chỉ chứa "phần thay đổi", không tự giải mã được.)
5. **RECORDING_POST:** tiếp tục ghi khung mới tới 21:40:20. Có sự kiện khác trong lúc này → kéo dài tới
   (lần mới + 15 s), gộp vào cùng clip. Phanh gấp rồi va chạm thì clip được ghi là **va chạm**.
6. **EXPORTING:** `ffmpeg -c copy` → `.mp4` (0.7 s); lấy telemetry của 30 s đó → `.gpx`; xóa `.h264`;
   ghi `.json` (loại, đỉnh g, ΔV, số giây trước/sau…) **sau cùng** → trang web chỉ hiện clip khi đã xong.
   Tổng cộng: **xem được ~16 s sau sự kiện**.
7. **Điện thoại:** trang web hỏi `/api/events` mỗi 3 s → clip mới hiện ra → bấm **Xem**.

---

## 3. Từng khối code (`src/`)

Mỗi module gồm `xxx.c` (code) + `xxx.h` (khai báo, mô tả thuật toán ở đầu file).

### 3.1. `main.c` – điều phối
- Đọc cấu hình (`config_load`), tạo thư mục `loop/`, `events/`.
- Ctrl+C / SIGTERM / mất kết nối SSH (SIGHUP) → dừng gọn: ghi nốt đoạn cuối và xuất xong clip đang dở.
- Tạo bộ đệm vòng (`pre_s + 3 = 18 s`), telemetry, rồi **khởi động lần lượt** các luồng:
  recorder → eventclip → storage → imu → gps → web.
- `write_osd()`: **mỗi giây** ghi dòng chữ vào `osd.txt` – `"2026-12-18 08:30:05 | 42 km/h | 21.00519, 105.84297 | 8 sat"`
  (chưa định vị: `"... | GPS: no fix"`). Ghi file tạm rồi đổi tên → ffmpeg không đọc phải file viết dở.
- Mỗi 5 s tính khung/s, in dòng `[trạng thái]`.
- `status_json()`: JSON trạng thái cho `/api/status` (web gọi trực tiếp).
- Khi dừng: tắt các luồng theo thứ tự ngược, để ffmpeg ghi nốt đoạn cuối.

### 3.2. `config.c` – đọc `config/dashcam.ini`
- Dùng thư viện **inih** (third_party) đọc từng dòng `khóa = giá trị` theo mục `[imu]`, `[detector]`...
- `config_defaults()`: giá trị mặc định nếu file thiếu khóa.
- `demo_mode = 1` → ngưỡng va chạm 5 km/h, đoạn ghi 10 s (đặt trong `config_load()`), giữ 10 đoạn (`storage.c`).
- **Một file cấu hình dùng chung** cho chương trình, mô hình SystemC và Simulink → luôn cùng ngưỡng.

### 3.3. `imu.c` – đọc MPU-6050 + luồng 100 Hz
- `imu_open()`: mở `/dev/i2c-1`, đọc thử WHO_AM_I để biết chip có trả lời không, reset, đánh thức, bật bộ lọc số trong chip
  (DLPF ~44 Hz), chọn dải ±8 g (4096 đơn vị = 1 g).
- `imu_read()`: đọc **6 byte** từ thanh ghi 0x3B trong một giao dịch I²C → ax, ay, az (đơn vị g).
- `sample_loop()`: `clock_nanosleep` tới **mốc tuyệt đối** (mỗi 10 ms) → nhịp đều (jitter đo được 9 µs);
  mỗi mẫu gọi `detector_update()`; có sự kiện → `eventclip_trigger()`. Va chạm thêm trong lúc COOLDOWN
  (detector chỉ đếm vào `merged`) cũng được báo, để có dòng trong `events.log` và kéo dài clip.
- Luồng `run()`: mở IMU rồi chạy `sample_loop()`. Đọc lỗi liên tục 1 s (lỏng dây), hoặc cả 3 trục đúng bằng 0
  (chip vừa mất điện) → web báo "Không có", thử mở lại mỗi 5 s. Nối lại thì giữ `g0` cũ, không hiệu chỉnh lại.
- Không có IMU → chương trình vẫn ghi vòng lặp, chỉ không có clip sự kiện.

### 3.4. `detector.c` – phát hiện va chạm / phanh gấp ★ quan trọng nhất
C thuần, **không phụ thuộc phần cứng** → cùng một file chạy trên Pi và trong mô hình SystemC.

Mỗi mẫu (t, ax, ay, az):
1. **Hiệu chỉnh 2 s đầu:** trung bình 200 mẫu → vector trọng lực + sai số chip `g0`. (Phải để yên.)
2. **Theo dõi trọng lực:** nếu đứng yên (|a| ≈ |g0| và hai mẫu liền nhau gần như bằng nhau)
   → `g0` trôi chậm về giá trị mới (hằng số 2 s). Sửa lỗi lệch khi hộp bị xoay (0.4 g → 0.02 g).
3. **Tín hiệu:**
   - `a_dyn = a − g0` (gia tốc động, ≈ 0 khi yên);
   - **ΔV** = |tổng a_dyn của 15 mẫu gần nhất| × 9.81 × 0.01 × 3.6 [km/h] – tổng chạy: cộng mẫu mới,
     trừ mẫu cũ nhất;
   - `long_f` = gia tốc theo trục dọc xe (`long_axis`), lọc thông thấp IIR: `y += 0.2 × (x − y)`.
4. **Máy trạng thái:**
   ```
   IDLE ──ΔV ≥ 8 km/h──────────────────────────► EVENT(crash) ─► COOLDOWN
   IDLE ──long_f < −0.45 g──► BRAKE_CANDIDATE ──giữ ≥ 300 ms──► EVENT(brake) ─► COOLDOWN
                               └─ hết phanh trước 300 ms ─► IDLE
   COOLDOWN ──va chạm nữa: gộp, đếm lại 10 s──► COOLDOWN ──hết 10 s──► IDLE
   ```
   Căn cứ: va chạm theo tiêu chuẩn hộp đen ô tô EDR (49 CFR 563); phanh theo Simons-Morton 2012.

### 3.5. `recorder.c` – camera, in chữ, ghi vòng lặp
- Khởi động 3 tiến trình con (qua `proc.c`) nối thành chuỗi:
  1. `rpicam-vid --codec yuv420 --width 1920 --height 1080 --framerate 30 --mode 1640:1232 -o -`
     (ảnh thô; `--mode 1640:1232`: lấy đủ góc nhìn cảm biến);
  2. `ffmpeg -f rawvideo ... -vf drawtext=textfile=osd.txt:reload=15 -c:v h264_v4l2m2m -g 30 -bsf:v dump_extra -f h264 -`
     (vẽ chữ, nén **phần cứng**, keyframe mỗi giây, gửi lại thông tin giải mã SPS/PPS trước mỗi keyframe);
  3. `ffmpeg -f h264 -i - -c copy -f segment -segment_time 60 ... seg_%Y%m%d_%H%M%S.ts` (chỉ **cắt** thành file).
- Luồng recorder đọc H.264 từ (2) theo khối 64 KB → ghi vào stdin của (3) **và** đưa vào `h264.c` tách khung.
- Một tiến trình con chết, hoặc 10 s không có dữ liệu (camera treo, `wait_data()`) → dừng tất cả, chờ 1 s,
  khởi động lại (đếm ở `restarts`).

### 3.6. `h264.c` – tách luồng H.264 thành khung
- Luồng H.264 là chuỗi "NAL", mỗi NAL bắt đầu bằng mã `00 00 01`.
- Byte sau mã cho biết loại: **5 = keyframe (IDR)**, 1 = khung thường, 7/8 = SPS/PPS (thông tin giải mã).
- Một **khung mới** bắt đầu ở SPS/PPS hoặc ở lát cắt có `first_mb = 0`.
- Gom đủ một khung → gọi callback (recorder đưa vào bộ đệm vòng kèm cờ keyframe).

### 3.7. `ringbuf.c` – bộ đệm vòng 18 s trong RAM
- Mảng vòng các khung: dữ liệu, số thứ tự `seq`, mốc thời gian, cờ keyframe.
- `push()`: thêm khung; khung cũ hơn 18 s bị bỏ.
- **Đếm tham chiếu (ref-count):** luồng ghi clip "mượn" khung (`get_from`) rồi trả (`release`). Khung bị bỏ
  khỏi vòng mà còn đang được mượn thì chưa giải phóng → **luồng camera không bao giờ phải chờ** việc ghi thẻ.
- `find_keyframe_before(t)`: tìm keyframe để clip bắt đầu đúng chỗ.
- `wait()`: luồng clip ngủ chờ khung mới (không tốn CPU).
- Vì sao 18 s: 15 s trước sự kiện + tối đa 1 s lùi về keyframe + dư cho độ trễ phát hiện.

### 3.8. `eventclip.c` – ghi clip sự kiện
- `eventclip_trigger()` (gọi từ luồng IMU): in `>>> SỰ KIỆN ...`, ghi `events.log`, đưa vào hàng đợi.
- Luồng `run()` → `record_clip()` theo máy trạng thái **IDLE → DUMPING_PRE → RECORDING_POST → EXPORTING**
  (phần 2, bước 4–6). Tên file theo **giờ thực lúc xảy ra sự kiện**.
  `write_frames()` ghi các khung và gộp sự kiện; `record_clip()` đặt tên file, gọi xuất MP4/GPX, ghi JSON.
- `evt_*.json`: loại, đỉnh g, ΔV, số giây trước/sau, số khung, số sự kiện gộp. Khi gộp: có va chạm thì loại là
  `crash` (tên file giữ theo sự kiện đầu), đỉnh lấy lần mạnh nhất.
- Xuất lỗi (thẻ đầy) → in `MP4 LỖI`, giữ lại `.h264`, không tính vào số clip.

### 3.9. `exporter.c` – MP4 và GPX
- `exporter_to_mp4()`: `ffmpeg -c copy -movflags +faststart` (+faststart: đưa mục lục lên đầu file để trình
  duyệt phát ngay, tua được). Ghi ra file tạm rồi đổi tên → web không bao giờ thấy file dở.
- `exporter_gpx()`: các điểm GPS hợp lệ trong khoảng thời gian clip → file GPX (Google Earth, gpx.studio).

### 3.10. `gps.c` – GPS NMEA + luồng 1 Hz
- `gps_open()`: mở `/dev/serial0` chế độ thô 9600 baud (termios); **hoặc** mở file `.nmea` để phát lại (demo
  trong phòng). Ghi lại NMEA thô vào `data_dir/gps/` (làm file phát lại sau này).
- `nmea_checksum_ok()`: XOR các ký tự giữa `$` và `*`, so với 2 chữ số hex.
- `nmea_parse()`: đọc **RMC** (A/V, vĩ độ, kinh độ, tốc độ knot × 1.852 → km/h) và **GGA** (số vệ tinh).
  Bỏ qua câu sai checksum hoặc quá dài. Chấp nhận `$GP` (NEO-6M) và `$GN`. Tọa độ `ddmm.mmmm` → độ = dd + mm.mmmm/60.
- Luồng `run()`: mỗi câu RMC → 1 bản ghi telemetry; mất GPS → vẫn ghi "chưa định vị" đều đặn.
  Quá 3 s không có câu RMC (tuột dây) → xóa vị trí cũ, video ghi `GPS: no fix`.

### 3.11. `telemetry.c` – nhật ký GPS 1 Hz
- Vòng 600 bản ghi (10 phút): mốc monotonic, giờ thực, có định vị không, tọa độ, tốc độ.
- `telemetry_range(t0, t1)`: lấy bản ghi trong khoảng thời gian của clip → GPX. Có khóa (mutex).

### 3.12. `storage.c` – xoay vòng thẻ nhớ
- Mỗi 5 s: liệt kê `seg_*.ts` (tên có giờ → sắp theo tên = theo thời gian), **không đụng
  file đang ghi** (file cuối danh sách, hoặc file vừa được sửa trong 10 s – phòng khi đồng hồ bị chỉnh lùi).
- Chế độ demo: giữ tối đa 10 đoạn.
- Thẻ trống < 15 % → xóa file cũ nhất tới khi trống ≥ 20 % (hai ngưỡng để không xóa lắt nhắt).
- `events/` không bao giờ bị xóa.
- `list_files()`: liệt kê file theo tên, dùng chung với `web.c`.

### 3.13. `web.c` – máy chủ web (Mongoose)

| Đường dẫn | Trả về |
|---|---|
| `/api/status` | JSON trạng thái (gọi `status_json()` của main) |
| `/api/events` | gộp các `evt_*.json`, mới nhất trước, kèm có mp4/gpx không |
| `/api/segments` | danh sách `seg_*.ts` + dung lượng |
| `/events/<file>` | clip MP4/GPX (hỗ trợ **Range** → tua được) |
| `/play/<seg>.mp4` | đổi đoạn `.ts` → MP4 (copy, 0.6–1.7 s), giữ khoảng 10 file trong `cache/`, rồi phát; đoạn đang ghi thì trả lỗi 409 |
| `/loop/<file>` | tải đoạn `.ts` |
| `/` | giao diện trong thư mục `web/` |

An toàn: tên đoạn ghi phải đúng mẫu `seg_YYYYmmdd_HHMMSS`; Mongoose chặn đường dẫn `../`.

### 3.14. `timeutil.c` – thời gian
`mono_now()`, `mono_sleep_until()` (ngủ tới mốc tuyệt đối), `sleep_ms()`, `mono_timespec()` và `cond_init_mono()`
(chờ có hạn theo đồng hồ monotonic, dùng trong `ringbuf.c`, `eventclip.c`), `real_time_str()` (giờ thực theo định dạng),
`clock_synced()` (đã đồng bộ Internet chưa), `rtc_temperature()` (nhiệt độ DS3231 qua `/sys/class/hwmon`).

### 3.15. `proc.c` – chạy chương trình con
- `proc_spawn()`: `fork` + `execvp`, nối ống (pipe) stdin/stdout. stdin của con có thể là ống mới, đầu ra của
  chương trình con khác (`in_fd`, để nối camera → ffmpeg OSD), hoặc rỗng (`/dev/null`).
- Mỗi con nằm trong nhóm tiến trình riêng → Ctrl+C chỉ tới `dashcam`, không giết ffmpeg đang xuất clip.
- `proc_run()`: chạy và chờ xong (xuất MP4, đổi đoạn ghi sang MP4).
- `proc_stop()`: gửi tín hiệu, chờ, quá giờ thì `SIGKILL`.

---

## 4. Giao diện web (`web/`)

- `index.html`: thanh trên (chấm ghi, đồng hồ), 6 thẻ trạng thái, trình phát, 2 tab.
- `app.js`: mỗi 3 s gọi 3 API và chỉ vẽ lại phần thay đổi (không gián đoạn video đang xem); đọc giờ từ tên file;
  nút **Xem** mở `/events/...mp4` hoặc `/play/...mp4`.
- `style.css`: giao diện tối, 6 → 3 → 2 cột theo độ rộng màn hình.

---

## 5. Các thư mục khác

| Thư mục | Nội dung |
|---|---|
| `config/dashcam.ini` | mọi thông số (ngưỡng, video, GPS, web, demo) |
| `scripts/setup_pi.sh` | cấu hình Pi lần đầu: bật I²C, UART cho GPS, RTC trên GPIO23/24 |
| `scripts/deploy.sh` | biên dịch chéo trên laptop (`aarch64-linux-gnu-gcc`) và chép lên Pi |
| `scripts/build_on_pi.sh` | biên dịch ngay trên Pi (khi máy tính không phải Linux) |
| `cmake/toolchain-aarch64.cmake` | báo CMake dùng trình biên dịch ARM 64-bit |
| `systemd/usb-power-off.service` | tắt bộ điều khiển USB hỏng (đỡ báo lỗi, đỡ hao điện) |
| `demo/route_demo.nmea` | lộ trình GPS mẫu để demo trong phòng |
| `third_party/` | inih (đọc ini, BSD), mongoose (web, GPLv2) |
| `models/` | UML, SystemC (gọi lại `detector.c`), Simulink/Stateflow, dữ liệu IMU |

---

## 6. Các con số đã đo trên Pi

| Đại lượng | Giá trị |
|---|---|
| Ghi vòng lặp có chữ 1080p30 | 29.9–30.1 khung/s, 99.8 % khung, CPU toàn máy 17 %, ≤ 41 °C (có quạt) |
| Nhịp IMU | 100.00 Hz, jitter 9 µs |
| Bộ đệm vòng | 18 s ≈ 18 MB RAM |
| Clip sự kiện | 15.05–15.25 s trước, 15.01 s sau; xem được sau ~16 s |
| Chạy liên tục 29 phút (bản trước, không chữ) | 29.99 khung/s, 0 lần khởi động lại, RAM chương trình 25 MB |
| RTC | mất điện 14 phút, lệch 0.4 s |
