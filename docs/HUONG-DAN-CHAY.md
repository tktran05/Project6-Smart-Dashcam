# Hướng dẫn: từ mã nguồn tới chạy được Smart Dashcam trên Raspberry Pi

Làm theo thứ tự. Mỗi bước có **lệnh** + **giải thích lệnh đó làm gì**. Bước nào đã làm rồi (ví dụ Pi đã cài sẵn)
thì bỏ qua.

> Quy ước: dòng bắt đầu bằng `laptop$` gõ trên máy tính, `pi$` gõ trên Pi (sau khi `ssh` vào).
> Thay `192.168.0.10` bằng IP thật của Pi.

---

## 0. Hệ thống làm gì (đọc 2 phút)

```
 Camera ─ảnh thô─► ffmpeg vẽ chữ (giờ | km/h | tọa độ) ─► nén H.264 PHẦN CỨNG ─► dashcam ─┬─► loop/  (đoạn 60 s, tự xoay vòng)
                                                                                         └─► RAM: 18 s gần nhất
 MPU-6050 (100 Hz) ─► detector: ΔV ≥ 8 km/h / 150 ms = va chạm; −0.45 g ≥ 300 ms = phanh gấp
                       └─► lấy 15 s trước (từ RAM) + 15 s sau ─► events/evt_*.mp4 + .gpx + .json
 GPS ─► tốc độ, tọa độ (in lên video, GPX)          RTC ─► giờ đúng khi không có mạng
 Web cổng 8000 ─► điện thoại xem / tải clip
```

Tất cả là **một chương trình C** tên `dashcam`, chạy trên Pi. Chi tiết từng khối: `docs/GIAI-THICH-HE-THONG.md`.

### Hai cách biên dịch – chọn một

| Cách | Khi nào dùng | Giống tutorial nào |
|---|---|---|
| **A. Cross-compile trên laptop** (khuyên dùng) | máy tính chạy **Linux / Ubuntu** | tut1, tut5: `aarch64-linux-gnu-gcc` trên laptop, chép file chạy sang Pi |
| **B. Biên dịch ngay trên Pi** | máy tính là **Windows / macOS**, hoặc không muốn cài trình biên dịch | chỉ cần `ssh` + `scp` |

**Cross-compile là gì:** laptop dùng chip x86, Pi dùng chip ARM 64-bit – file chạy của máy này không chạy được trên
máy kia. Trình biên dịch chéo `aarch64-linux-gnu-gcc` chạy trên laptop nhưng **tạo ra file chạy cho ARM**. Laptop
biên dịch nhanh hơn Pi nhiều và không cần cài công cụ lên Pi.

---

## 1. Chuẩn bị phần cứng (một lần)

### 1.1. Nối dây – **RÚT ĐIỆN Pi trước khi cắm**

| Linh kiện | Chân linh kiện → chân Pi (đánh số vật lý, pin 1 ở đầu xa cổng USB, đế hàn vuông) |
|---|---|
| Camera v2 | cáp dẹt vào cổng CAMERA (mặt tiếp xúc kim loại hướng về cổng HDMI) |
| MPU-6050 | VCC→**1**, SDA→**3**, SCL→**5**, GND→**9** |
| DS3231 | SDA→**16**, VCC→**17**, SCL→**18**, GND→**20** |
| GPS NEO-6M | VCC→**4** (5V), GND→**6**, **RX→8**, **TX→10** (nối chéo TX↔RX) |
| Quạt 5V | đỏ→**2**, đen→**14** |

Hình: `docs/wiring_fan.png`. Đọc **chữ in trên từng board** trước khi cắm. Cắm điện xong sờ các module 10 giây:
nóng rát → rút điện ngay.

### 1.2. Lắp hộp
- MPU-6050 gắn **cứng**, nằm phẳng, **mũi tên trục X chỉ về phía trước xe** (chương trình hiểu trục X là
  hướng tiến; lắp khác thì sửa `long_axis`, `long_sign` trong `config/dashcam.ini`).
- Anten GPS **ra ngoài vỏ kim loại**, hướng lên trời. Camera nhìn về phía trước. Hộp của nhóm gắn camera
  **ngược** nên cấu hình có `rotation = 180`; gắn xuôi thì đặt `rotation = 0`.
- Lót cách điện dưới Pi và các module (vỏ kim loại dẫn điện).

---

## 2. Chuẩn bị Pi (một lần – Pi của nhóm đã làm xong, Pi mới mới cần)

### 2.1. Hệ điều hành
Ghi **Raspberry Pi OS Lite (64-bit)** vào thẻ nhớ bằng Raspberry Pi Imager, bật SSH, đặt tên máy `dashcam`,
tài khoản `pi`, Wi-Fi (Wi-Fi nhà hoặc hotspot điện thoại). Cắm thẻ, cắm nguồn **5V 3A**, đợi ~1 phút.

### 2.2. Đăng nhập
```bash
laptop$ ssh pi@dashcam.local          # hoặc: ssh pi@192.168.0.10
```
`ssh` mở một cửa sổ lệnh của Pi trên laptop (Pi không có màn hình). Windows 10/11 có sẵn `ssh` trong PowerShell.
Không biết IP: xem trong trang quản lý router / danh sách thiết bị của hotspot điện thoại.

### 2.3. Cài phần mềm cần cho dashcam
```bash
pi$ sudo apt update
pi$ sudo apt install -y ffmpeg rpicam-apps-lite fonts-dejavu-core i2c-tools
```
| Gói | Để làm gì |
|---|---|
| `ffmpeg` | vẽ chữ lên video, gọi bộ nén phần cứng `h264_v4l2m2m`, cắt đoạn, xuất MP4 |
| `rpicam-apps-lite` | `rpicam-vid`: lấy ảnh từ camera |
| `fonts-dejavu-core` | phông chữ để in lên video |
| `i2c-tools` | lệnh `i2cdetect` để kiểm tra IMU |

### 2.4. Bật I²C, UART cho GPS, RTC
Chép script lên Pi (từ thư mục dự án trên laptop) rồi chạy:
```bash
laptop$ scp -r scripts pi@192.168.0.10:~/
pi$ sudo bash ~/scripts/setup_pi.sh && sudo reboot
```
Script làm 4 việc: bật I²C (cho MPU-6050); tắt console trên cổng serial và bật UART phần cứng (cho GPS);
tắt Bluetooth để GPS dùng UART chính; khai báo DS3231 là đồng hồ hệ thống trên I²C thứ hai (pin 16, 18).

### 2.5. Kiểm tra từng linh kiện (sau khi Pi khởi động lại)
```bash
pi$ rpicam-hello --list-cameras         # phải có: imx219
pi$ i2cdetect -y 1                      # phải có ô 68 (MPU-6050)
pi$ timedatectl                         # có dòng "RTC time" (DS3231)
pi$ stty -F /dev/serial0 9600 raw && timeout 3 cat /dev/serial0     # các dòng $GPRMC, $GPGGA (GPS)
pi$ vcgencmd get_throttled              # 0x0 = nguồn đủ
```

---

## 3. Lấy mã nguồn

```bash
laptop$ git clone https://github.com/dkvippro2k5/Smart-Dashcam.git smart-dashcam   # khi repo đã đẩy lên
laptop$ cd smart-dashcam
```
Chưa có trên GitHub thì chép nguyên thư mục `smart-dashcam` (USB / Zalo / Drive) sang máy.

---

## 4A. Cách A – Cross-compile trên laptop Linux

### 4A.1. Cài trình biên dịch chéo (một lần)
```bash
laptop$ sudo apt install -y cmake gcc-aarch64-linux-gnu rsync
laptop$ aarch64-linux-gnu-gcc --version        # kiểm tra đã có
```

### 4A.2. Biên dịch
```bash
laptop$ cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64.cmake
laptop$ cmake --build build -j
laptop$ file build/dashcam
# → ELF 64-bit LSB pie executable, ARM aarch64 ...      (file cho Pi, KHÔNG chạy được trên laptop)
```
- `cmake -B build ...`: tạo thư mục `build/` và cấu hình. `toolchain-aarch64.cmake` bảo CMake dùng
  `aarch64-linux-gnu-gcc` thay vì `gcc` của laptop. Chỉ cần chạy lần đầu.
- `cmake --build build -j`: biên dịch 15 file trong `src/` + 2 thư viện `third_party/` thành **một file** `build/dashcam`
  (`-j`: dùng nhiều nhân cho nhanh).
- `file`: xác nhận file được tạo cho ARM aarch64.

### 4A.3. Chép sang Pi
```bash
laptop$ ssh pi@192.168.0.10 exit                 # chỉ lần đầu: gõ "yes" để laptop ghi nhớ Pi
laptop$ PI=pi@192.168.0.10 scripts/deploy.sh
```
Script biên dịch lại (nếu có thay đổi) rồi dùng `rsync` chép sang `~/smart-dashcam/` trên Pi: file chạy `dashcam`,
thư mục `config/`, `web/`, `demo/`, `scripts/`, `systemd/`. `rsync` chỉ chép phần thay đổi nên lần sau rất nhanh.

Không dùng script cũng được:
```bash
laptop$ rsync -a build/dashcam config web demo pi@192.168.0.10:~/smart-dashcam/
```

> Mẹo: tạo khóa SSH để khỏi gõ mật khẩu mỗi lần (như tut2/tut5):
> `ssh-keygen -t ed25519` (Enter hết) rồi `ssh-copy-id pi@192.168.0.10`.

---

## 4B. Cách B – Biên dịch ngay trên Pi (máy tính Windows / macOS)

```bash
laptop$ scp -r smart-dashcam pi@192.168.0.10:~/        # chép cả thư mục mã nguồn sang Pi (PowerShell cũng được)
pi$ cd ~/smart-dashcam
pi$ bash scripts/build_on_pi.sh                         # ~16 s
# → Xong: /home/pi/smart-dashcam/dashcam
```
Script gọi `gcc` của Pi (có sẵn trong Raspberry Pi OS) biên dịch toàn bộ `src/*.c` + `third_party` thành `./dashcam`.
Sửa code thì chép lại file đã sửa rồi chạy lại script.

---

## 5. Chạy

```bash
laptop$ ssh pi@192.168.0.10
pi$ cd ~/smart-dashcam
pi$ ./dashcam -c config/dashcam.ini
```
**Để hộp nằm yên 2 giây đầu** (IMU đo trọng lực để hiệu chỉnh). Màn hình in ra:

```
imu: bus=1 addr=0x68 rate=100 Hz range=±8 g ...                 ← cấu hình đọc từ dashcam.ini
detector: crash ΔV>=8.0 km/h in 150 ms, brake<-0.45 g ...        ← ngưỡng đang dùng
[recorder] đang ghi (camera 5893, osd 5894, segment 5891)       ← 3 chương trình con đã chạy
[gps] đọc /dev/serial0
[web] clip browser: http://<ip-cua-pi>:8000/
[imu] MPU-6050 OK – để thiết bị yên 2 s để hiệu chỉnh
[trạng thái] 29.9 khung/s, đệm 18.0 s (18.0 MB), sự kiện 0, clip 0 (IDLE), khởi động lại 0, GPS FIX 8 vệ tinh 0 km/h
```
| Trong dòng `[trạng thái]` | Ý nghĩa | Bình thường |
|---|---|---|
| `khung/s` | tốc độ ghi | ~30 |
| `đệm` | số giây video trong RAM | tăng dần tới 18 s |
| `sự kiện / clip` | số lần phát hiện / số clip đã lưu | |
| `(IDLE)` | trạng thái ghi clip: IDLE, DUMPING_PRE, RECORDING_POST, EXPORTING | |
| `khởi động lại` | số lần camera/ffmpeg bị lỗi và tự chạy lại | 0 |
| `GPS FIX / chưa fix` | GPS đã định vị chưa | trong nhà thường "chưa fix" |

Khi có sự kiện:
```
>>> SỰ KIỆN crash  đỉnh 6.10 g  ΔV 9.2 km/h  (2026-12-18 08:30:05.120)
[eventclip] /home/pi/dashcam_data/events/evt_20261218_083005_crash: 905 khung, trước 15.10 s, sau 15.01 s, gộp 0, MP4 OK, xong sau 16.0 s
```

**Dừng:** `Ctrl+C` (chương trình ghi nốt đoạn cuối, xuất xong clip đang dở rồi thoát). Mất kết nối SSH thì chương
trình cũng **dừng** như vậy, nên giữ cửa sổ SSH mở trong lúc ghi. **Tắt Pi:** `sudo poweroff`, đợi đèn xanh tắt
rồi mới rút điện (rút ngang có thể hỏng file đang ghi).

### Dữ liệu nằm ở đâu
```bash
pi$ ls ~/dashcam_data/loop          # đoạn ghi vòng lặp seg_*.ts (có chữ in sẵn)
pi$ ls ~/dashcam_data/events        # clip sự kiện evt_*.mp4 + .gpx + .json
pi$ cat ~/dashcam_data/events.log   # mỗi sự kiện 1 dòng: giờ, loại, đỉnh g, ΔV
pi$ ls ~/dashcam_data/gps           # log NMEA thô (dùng để phát lại khi demo)
```

---

## 6. Xem trên điện thoại

Điện thoại vào **cùng mạng Wi-Fi** với Pi (ví dụ cả hai dùng hotspot của điện thoại), mở trình duyệt:
```
http://192.168.0.10:8000
```
- 6 thẻ trạng thái: ghi hình, IMU, GPS, thẻ nhớ, đồng hồ, CPU.
- Tab **Clip sự kiện**: Xem / Tải / GPX. Tab **Ghi vòng lặp**: Xem / Tải từng đoạn.

---

## 7. Thử phát hiện sự kiện

| Thử | Cách làm | Kết quả mong đợi |
|---|---|---|
| Va chạm (trong phòng) | đặt `demo_mode = 1` trong `config/dashcam.ini`, chạy lại, **lắc mạnh / đập** hộp | `>>> SỰ KIỆN crash`, 16 s sau có clip trên web |
| Phanh gấp (ngoài trời) | `demo_mode = 0`, ngồi xe, chạy ~20–30 km/h rồi **phanh gấp an toàn** | `>>> SỰ KIỆN brake` |
| Không báo nhầm | đi bình thường, qua gờ giảm tốc | không có sự kiện |
| Demo GPS trong phòng | `[gps] replay = demo/route_demo.nmea` | web và video có tốc độ, tọa độ (lộ trình mẫu) |

Sửa `config/dashcam.ini` **không cần biên dịch lại** – chỉ cần Ctrl+C rồi chạy lại `./dashcam`.
Muốn sửa trên Pi: `nano config/dashcam.ini` (Ctrl+O, Enter để lưu; Ctrl+X để thoát).

Ghi số liệu khi test: mỗi lần làm một hành động, ghi **giờ:phút + loại hành động** vào điện thoại, sau đó so với
`events.log` → biết lần nào bắt đúng, lần nào sót, lần nào báo nhầm.

---

## 8. Lỗi thường gặp

| Hiện tượng | Nguyên nhân / cách sửa |
|---|---|
| `ssh: Could not resolve hostname dashcam.local` | dùng IP thay cho tên: `ssh pi@192.168.0.10` |
| `[imu] không thấy MPU-6050` | dây pin 1/3/5/9; `i2cdetect -y 1` phải có `68`. Cắm lại dây là tự nhận sau ~5 s, không cần chạy lại |
| `[recorder] camera không gửi dữ liệu` | camera treo quá 10 s, chương trình tự khởi động lại; lặp lại nhiều lần thì kiểm tra cáp |
| `[eventclip] lỗi ghi ... (thẻ đầy?)`, `MP4 LỖI` | thẻ đầy: chép rồi xóa bớt clip cũ trong `~/dashcam_data/events` |
| `[gps] không mở được GPS` | chưa chạy `setup_pi.sh`; hoặc dây TX GPS chưa vào pin 10 |
| `khởi động lại` tăng liên tục | camera lỏng cáp, hoặc chương trình khác đang dùng camera (`pidof rpicam-vid`); xem `~/dashcam_data/recorder.log` |
| `khung/s` thấp, Pi tự khởi động lại | nguồn yếu: `vcgencmd get_throttled` khác `0x0` → dùng nguồn 5V 3A |
| Web không mở được | điện thoại và Pi khác mạng; Pi trong hộp kim loại (Wi-Fi yếu); sai cổng 8000 |
| `Exec format error` khi chạy `./dashcam` | đã chép file biên dịch cho laptop (x86) – phải dùng `build/` từ bước 4A hoặc biên dịch trên Pi (4B) |
| `Permission denied` khi chạy `./dashcam` | `chmod +x dashcam` |
| Clip không có tốc độ / tọa độ | GPS chưa định vị (ra chỗ thoáng 1–5 phút) – video ghi `GPS: no fix` |

---

## 9. Sau khi sửa code (vòng làm việc hằng ngày)

```bash
# Cách A (laptop Linux)
laptop$ PI=pi@192.168.0.10 scripts/deploy.sh        # biên dịch + chép
pi$ cd ~/smart-dashcam && ./dashcam -c config/dashcam.ini

# Cách B (biên dịch trên Pi)
laptop$ scp src/eventclip.c pi@192.168.0.10:~/smart-dashcam/src/     # chép file đã sửa
pi$ cd ~/smart-dashcam && bash scripts/build_on_pi.sh && ./dashcam -c config/dashcam.ini
```
