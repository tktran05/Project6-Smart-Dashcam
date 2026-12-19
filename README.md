# Smart Dashcam with Event-Triggered Clips

An embedded dashcam on the Raspberry Pi 4. It records video continuously and automatically saves a clip when it detects a crash or harsh braking.

Project #6 – Embedded Multimedia Systems, Hanoi University of Science and Technology (HUST).
Team: **Trần Trung Kiên**, **Dương Văn Kiên**.

## Features

- **Loop recording:** 1080p at 30 fps with hardware H.264 encoding, split into 60-second segments. The oldest segments are deleted when the SD card is nearly full.
- **IMU-based event detection** at a 100 Hz sampling rate:
  - Crash: change in velocity (delta-V) ≥ 8 km/h within 150 ms
  - Harsh braking: longitudinal deceleration ≥ 0.45 g for at least 300 ms
- **Event clips:** 15 s of pre-event and 15 s of post-event video, exported as MP4 with a GPX track when GPS data is available.
- **On-screen display (OSD):** time, speed and GPS coordinates are burned into every frame.
- **Web clip browser:** view device status, play and download clips from a phone or laptop.

## Hardware

Disconnect the power before wiring. Pin numbers are physical pin numbers on the Raspberry Pi 40-pin header.

| Component | Interface | Connection to the Raspberry Pi |
|---|---|---|
| Camera Module v2 | CSI | CAMERA connector |
| MPU-6050 IMU | I²C | VCC→1 (3.3 V), SDA→3, SCL→5, GND→9; X-axis points toward the front of the vehicle |
| DS3231 RTC | I²C (separate software bus) | VCC→17 (3.3 V), SDA→16, SCL→18, GND→20 |
| NEO-6M GPS receiver | UART | VCC→4 (5 V), GND→6, TX→10, RX→8; antenna faces the sky |
| 5 V cooling fan | – | red→2, black→14 |

![Wiring diagram](docs/wiring_fan.png)

## Getting started

For the first-time Raspberry Pi setup and required packages, see the [step-by-step guide](docs/HUONG-DAN-CHAY.md) (in Vietnamese).

```bash
# On a Linux laptop: cross-compile and deploy to the Raspberry Pi
PI=pi@<Pi IP address> scripts/deploy.sh

# On the Raspberry Pi: run the program, press Ctrl+C to stop
cd ~/smart-dashcam && ./dashcam
```

Keep the device still for the first 2 seconds while the IMU is calibrated. Then open `http://<Pi IP address>:8000` on a device connected to the same Wi-Fi network.

Recordings and event clips are stored in `~/dashcam_data/`. All thresholds and settings are in `config/dashcam.ini`; restart the program to apply changes.

For an indoor demo, set `demo_mode = 1` (lowers the crash threshold to 5 km/h) and `replay = demo/route_demo.nmea` (replays a sample GPS log).

## Project structure

| Directory | Contents |
|---|---|
| `src/` | main program, written in C |
| `web/` | web clip browser front end |
| `config/` | configuration file shared by the device and the models |
| `scripts/`, `cmake/`, `systemd/` | Raspberry Pi setup, cross-compilation and deployment |
| `models/` | UML, SystemC/TLM and Simulink/Stateflow models, IMU datasets |
| `demo/` | sample GPS log (NMEA) |
| `docs/` | [setup guide](docs/HUONG-DAN-CHAY.md) and [system explanation](docs/GIAI-THICH-HE-THONG.md) (in Vietnamese), wiring diagrams |
| `third_party/` | inih and Mongoose libraries |

## Task assignment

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

## License

This program uses Mongoose (GPLv2) and is therefore released under GPLv2. The inih library is licensed under BSD-3-Clause.
