# Smart Dashcam with Event-Triggered Clips

Camera hành trình chạy trên Raspberry Pi 4: ghi hình liên tục, tự lưu clip khi va chạm hoặc phanh gấp.

Project #6 – môn Hệ thống nhúng đa phương tiện, Đại học Bách khoa Hà Nội.
Nhóm: **Trần Trung Kiên**, **Dương Văn Kiên**.

## Chức năng

- **Ghi vòng lặp:** 1080p, 30 khung/s, chia đoạn 60 s, tự xóa đoạn cũ khi thẻ nhớ gần đầy.
- **Phát hiện sự kiện bằng IMU:** va chạm (vận tốc đổi ≥ 8 km/h trong 150 ms) và phanh gấp (≥ 0.45 g trong ≥ 300 ms).
- **Clip sự kiện:** 15 s trước và 15 s sau sự kiện, xuất MP4 kèm đường đi GPX.
- **Thông tin trên video:** giờ, tốc độ và tọa độ GPS in lên mọi khung hình.
- **Clip browser:** trang web để xem trạng thái, xem và tải clip bằng điện thoại hoặc laptop.

## Phần cứng

Rút điện trước khi cắm dây. Số chân là số vật lý trên Pi.

| Linh kiện | Nối vào Pi |
|---|---|
| Camera Module v2 | cổng CAMERA (CSI) |
| IMU MPU-6050 | VCC→1 (3.3V), SDA→3, SCL→5, GND→9; trục X chỉ về phía trước xe |
| RTC DS3231 | VCC→17 (3.3V), SDA→16, SCL→18, GND→20 |
| GPS NEO-6M | VCC→4 (5V), GND→6, TX→10, RX→8; anten hướng lên trời |
| Quạt 5V | đỏ→2, đen→14 |

![Sơ đồ nối dây](docs/wiring_fan.png)

## Cách chạy

Cấu hình Pi lần đầu và cài các gói cần thiết: xem [hướng dẫn từng bước](docs/HUONG-DAN-CHAY.md).

```bash
# Trên laptop Linux: biên dịch và chép sang Pi
PI=pi@<IP của Pi> scripts/deploy.sh

# Trên Pi: chạy chương trình, Ctrl+C để dừng
cd ~/smart-dashcam && ./dashcam
```

Giữ hộp đứng yên 2 giây đầu để hiệu chỉnh IMU. Sau đó mở `http://<IP của Pi>:8000` trên thiết bị cùng mạng Wi-Fi.

Video và clip nằm trong `~/dashcam_data/`. Mọi ngưỡng và cài đặt nằm trong `config/dashcam.ini`, sửa xong chỉ cần chạy lại.
Để demo trong phòng, đặt `demo_mode = 1` (ngưỡng va chạm 5 km/h) và `replay = demo/route_demo.nmea` (GPS mẫu).

## Cấu trúc thư mục

| Thư mục | Nội dung |
|---|---|
| `src/` | chương trình chính viết bằng C |
| `web/` | giao diện clip browser |
| `config/` | file cấu hình, dùng chung cho thiết bị và mô hình |
| `scripts/`, `cmake/`, `systemd/` | cấu hình Pi, biên dịch, triển khai |
| `models/` | mô hình UML, SystemC/TLM, Simulink/Stateflow và dữ liệu IMU |
| `demo/` | lộ trình GPS mẫu |
| `docs/` | [hướng dẫn chạy](docs/HUONG-DAN-CHAY.md), [giải thích hệ thống](docs/GIAI-THICH-HE-THONG.md), hình nối dây |
| `third_party/` | thư viện inih và Mongoose |

## Phân công nhiệm vụ

### Trần Trung Kiên

1. Develop the IMU driver and read acceleration data continuously: `imu.c`
2. Design and implement the event detection algorithm for crashes and harsh braking: `detector.c`
3. Develop the GPS reader and store speed and position data: `gps.c`, `telemetry.c`
4. Implement the time, speed and GPS overlay on the recorded video: `main.c`, `recorder.c` (overlay part)
5. Export event clips to MP4 with a GPS track file: `exporter.c`
6. Build the configuration and time modules shared by the whole program: `config.c`, `timeutil.c`, `dashcam.ini`
7. Connect and assemble all hardware: camera, IMU, RTC and GPS on the Raspberry Pi
8. Build the Simulink/Stateflow model of the event detector and tune the thresholds: `models/simulink/`
9. Test the IMU, event detection and RTC on the device
10. Integrate all modules into one program and fix bugs (with Dương Văn Kiên): `main.c`, `proc.c`
11. Set up the build and deploy the program to the Raspberry Pi (with Dương Văn Kiên): `CMakeLists.txt`, `scripts/`
12. Test the complete system outdoors with GPS and harsh braking (with Dương Văn Kiên)

### Dương Văn Kiên

1. Develop the loop recorder that saves camera video into segment files: `recorder.c`
2. Develop the H.264 parser that splits the video stream into frames: `h264.c`
3. Implement the RAM buffer that keeps the latest seconds of video: `ringbuf.c`
4. Implement the event clip writer that saves video before and after each event: `eventclip.c`
5. Implement storage rotation that deletes old segments and keeps event clips: `storage.c`
6. Build the web clip browser to view status, play and download clips: `web.c`, `index.html`, `app.js`, `style.css`
7. Design the UML diagrams for the system structure and behavior: `models/uml/`
8. Build the SystemC/TLM model to simulate the system: `models/systemc/`
9. Test recording, storage rotation, event clips and long-run stability
10. Integrate all modules into one program and fix bugs (with Trần Trung Kiên): `main.c`, `proc.c`
11. Set up the build and deploy the program to the Raspberry Pi (with Trần Trung Kiên): `CMakeLists.txt`, `scripts/`
12. Test the complete system outdoors with GPS and harsh braking (with Trần Trung Kiên)

## Giấy phép

Chương trình dùng Mongoose (GPLv2) nên phát hành theo GPLv2. Thư viện inih dùng giấy phép BSD-3-Clause.
