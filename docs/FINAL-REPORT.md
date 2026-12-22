# Smart Dashcam with Event-Triggered Clips on Raspberry Pi 4

**Final Report – Multimedia Embedded Systems (Semester 20261)**

> **How to use this draft.** Text in `[square brackets]` must be filled in or checked by the team.
> Blocks marked **📷 Figure** explain how to produce each picture. Blocks marked **✏️ Note** are
> instructions for the authors. Delete all of them before submitting.
> The 20–30 page limit counts figures and tables. Source code must not appear in the report, so this
> draft describes commands, data formats and algorithms in prose, tables and diagrams.

---

## Project Information (must fit in the first 3 pages)

| Item | Value |
|---|---|
| (1) Project code | Project #6 |
| (2) Project title | Smart Dashcam with Event-Triggered Clips |
| (3) Project webpage | `[URL of the project page, e.g. GitHub Pages or the repository README]` |
| (8) Public GitHub repository (runnable source code) | `[https://github.com/dkvippro2k5/Smart-Dashcam – check that it is public and holds the final code]` |
| (6) Number of progress reports submitted | `[3: week 4, week 5, week 6 – confirm against what was actually turned in]` |
| (7) Technical requirements met | `[100 % (15/15) – see Table 0.2; lower it if an item is not demonstrated]` |

### (4) Group members

| Full name | Student ID (MSSV) |
|---|---|
| Trần Trung Kiên | `[MSSV]` |
| Dương Văn Kiên | `[MSSV]` |

### (5) Task allocation and completion level

**Table 0.1 – Task allocation**

| # | Task | Main source files / artefacts | Trần Trung Kiên | Dương Văn Kiên | Completion |
|---|---|---|---|---|---|
| 1 | IMU driver and 100 Hz sampling | `imu.c` | Lead | – | `[100 %]` |
| 2 | Crash and harsh-braking detection algorithm | `detector.c` | Lead | – | `[100 %]` |
| 3 | GPS NMEA reader and telemetry log | `gps.c`, `telemetry.c` | Lead | – | `[100 %]` |
| 4 | Clip export to MP4 and GPX | `exporter.c` | Lead | – | `[100 %]` |
| 5 | Configuration and time services | `config.c`, `timeutil.c`, `dashcam.ini` | Lead | – | `[100 %]` |
| 6 | Hardware wiring and assembly | camera, IMU, RTC, GPS, fan | Lead | Support (soldering) | `[100 %]` |
| 7 | Simulink/Stateflow model, threshold sweep | `models/simulink/` | Lead | – | `[ %]` |
| 8 | Loop recorder with on-screen display (camera → OSD → encoder → segments) | `recorder.c`, `main.c` (OSD text) | – | Lead | `[100 %]` |
| 9 | H.264 stream parser | `h264.c` | – | Lead | `[100 %]` |
| 10 | RAM ring buffer | `ringbuf.c` | – | Lead | `[100 %]` |
| 11 | Event clip writer (pre/post buffer) | `eventclip.c` | – | Lead | `[100 %]` |
| 12 | Storage rotation | `storage.c` | – | Lead | `[100 %]` |
| 13 | Web clip browser | `web.c`, `web/` | – | Lead | `[100 %]` |
| 14 | UML diagrams | `models/uml/` | – | Lead | `[100 %]` |
| 15 | SystemC/TLM model | `models/systemc/` | – | Lead | `[100 %]` |
| 16 | Integration, process control, debugging | `main.c`, `proc.c` | Shared | Shared | `[100 %]` |
| 17 | Build system and deployment | `CMakeLists.txt`, `cmake/`, `scripts/` | Shared | Shared | `[100 %]` |
| 18 | System tests (indoor and outdoor) | test tables in Section 6 | Shared | Shared | `[ %]` |
| 19 | Report, slides, demo | – | Shared | Shared | `[ %]` |
| | **Overall contribution** | | `[50 %]` | `[50 %]` | |

**Table 0.2 – Technical requirements of the assignment and how they are met**

| # | Requirement (from the project prompt) | Implementation | Met |
|---|---|---|---|
| R1 | Raspberry Pi + camera | Raspberry Pi 4 (4 GB) + Camera Module v2 (Sony IMX219) | Yes |
| R2 | IMU | MPU-6050-compatible 3-axis accelerometer, I²C, 100 Hz | Yes |
| R3 | GPS | u-blox NEO-6M, UART, NMEA 0183 | Yes |
| R4 | microSD storage | 64 GB microSD, loop recording with rotation | Yes |
| R5 | Hardware H.264 encoder | VideoCore VI encoder through V4L2 M2M (`h264_v4l2m2m`) | Yes |
| R6 | RTC | DS3231 on a dedicated software I²C bus, used as the system hardware clock | Yes |
| R7 | WP1: segmented loop recording with rotation | 60 s MPEG-TS segments; oldest deleted below 15 % free space | Yes |
| R8 | WP2: IMU event detection with pre/post buffer | ΔV crash rule + harsh-braking rule; 18 s RAM ring buffer; 15 s + 15 s clips | Yes |
| R9 | WP3: GPS/speed overlay and clip export | OSD burned into every frame before encoding; MP4 + GPX export | Yes |
| R10 | Software: Recorder | `recorder.c`, `h264.c`, `storage.c` | Yes |
| R11 | Software: Event detector | `imu.c`, `detector.c` | Yes |
| R12 | Software: Overlay renderer | OSD stage (`main.c` + ffmpeg `drawtext` before the encoder) | Yes |
| R13 | Software: Clip browser | Embedded web server (`web.c`) + responsive web page | Yes |
| R14 | Must be a real embedded system (runs on the Pi) | Whole program runs on the Pi, headless | Yes |
| R15 | At least 3 modelling languages/tools, SystemC and UML mandatory | UML (9 diagrams), SystemC/TLM-2.0, Simulink/Stateflow | `[Yes – confirm the Simulink model was run in MATLAB]` |

> ✏️ **Note:** if the Simulink model has not been run in MATLAB yet, either run it before the defense or
> set R15 to "Partly" and the total to 14.5/15 ≈ 97 %.

---

## Abstract

A dashcam has to record all the time but keep only the few seconds that matter. This project builds such a
device on a Raspberry Pi 4. Video from a CSI camera is stamped with the date, time, speed and GPS position,
compressed by the Pi's hardware H.264 encoder at 1080p and 30 frames/s, and stored as 60-second segments.
When the SD card is nearly full, the oldest segment is deleted. In parallel, an accelerometer is sampled at
100 Hz. A crash is detected when the change of velocity (ΔV) within 150 ms reaches 8 km/h, which is the trigger
rule of the US Event Data Recorder regulation (49 CFR Part 563). Harsh braking is detected when the filtered
longitudinal deceleration stays above a threshold for 300 ms. Because the last 18 seconds of compressed video
are always kept in RAM, each event produces a clip with 15 s before and 15 s after the event, without
re-encoding. Clips are exported as MP4 with a GPX track and can be watched and downloaded from a phone
through a built-in web server. The software is written in C (about 2,000 lines without comments) and runs as
one multi-threaded process. The system was modelled with UML, SystemC/TLM-2.0 and Simulink/Stateflow. The
SystemC model calls the same detector code as the device, and its timing matches the measurements on the Pi.
Measured results: steady 30 frames/s over a 29-minute run, a 100 Hz sampling loop with 9 µs jitter, clips with
15.05 s before and 15.01 s after the event, and clips ready to watch about 16 s after the event.

---

## 1. Introduction

### 1.1 Motivation

Road accidents are often disputed because nobody has a reliable record of the seconds before the impact.
A dashcam solves this, but continuous recording creates two problems:

1. **Storage.** One hour of 1080p video at 8 Mbit/s takes about 3.6 GB. A 64 GB card is full after about
   16 hours, so old video must be overwritten automatically ("loop recording").
2. **Finding the important part.** If everything is overwritten, the crash video is overwritten too. The device
   must recognise important moments by itself and protect them, including the time **before** the moment
   was recognised.

Commercial dashcams solve this with a "G-sensor": an accelerometer that marks a file as protected when the
acceleration exceeds a threshold. This project builds the same function from basic parts and goes further:
the detection rule is based on published references, the protected clip is cut exactly around the event,
and the result can be viewed on a phone.

### 1.2 Objectives

The project prompt (Project #6) requires:

- **WP1** – loop recording in segments with storage rotation;
- **WP2** – event detection with an IMU and a pre/post-event buffer;
- **WP3** – GPS/speed overlay and clip export;
- four software parts: Recorder, Event detector, Overlay renderer and Clip browser;
- a real embedded system running on the target board;
- at least three modelling tools, including SystemC and UML.

The team set the following measurable targets (from the project scope document):

| Target | Value |
|---|---|
| Video | 1920×1080, 30 frames/s, hardware H.264, ≈ 8 Mbit/s |
| Keyframe interval | 1 s (so a clip can start within 1 s of the wanted time without re-encoding) |
| IMU sampling | 100 Hz with stable timing |
| Clip content | 15 s before and 15 s after the event (±1 s) |
| Detection delay | ≤ 200 ms after the threshold is crossed |
| Robustness | Recording continues if the IMU or GPS fails; segments survive power loss |

### 1.3 Contributions

1. A complete dashcam running on a Raspberry Pi 4, written in C, with no Python at run time.
2. A **RAM pre-event buffer of compressed frames**: the compressed stream is split into frames and kept in a
   reference-counted ring buffer in RAM, so an event clip is just a copy of frames that already exist.
3. A **physically meaningful crash rule** (ΔV in 150 ms, from 49 CFR 563) instead of a peak-g threshold. On our
   recordings it removed the false alarm caused by putting the box down hard.
4. **OSD burned in before the hardware encoder**, like commercial dashcams, so every segment and every clip
   already carries time, speed and position, and clips never need re-encoding.
5. **One detector implementation shared by the device and the SystemC model**, and one configuration file shared
   by the device, SystemC and Simulink, so the models always use the device's real algorithm and thresholds.

### 1.4 Report structure

Section 2 gives the background. Section 3 analyses the requirements and constraints. Section 4 presents the
hardware and software design and the three models. Section 5 explains the implementation of each module.
Section 6 reports the test results, Section 7 discusses limitations and future work, and Section 8 concludes.

---

## 2. Literature and Technical Background

### 2.1 Dashcams and event data recorders

A consumer dashcam combines a camera, an encoder, removable storage and an accelerometer ("G-sensor").
Typical products let the user choose the sensitivity as a peak acceleration, for example "low = 2 g". The
weakness of a peak threshold is that a short knock (door slam, a hand tap, putting the device down) can produce
a higher peak than a real collision, because peak acceleration says nothing about how long the force lasts.

Vehicle **Event Data Recorders (EDRs)**, the "black boxes" built into cars, use a different rule. The US
regulation 49 CFR Part 563 [1] defines the trigger as a change of longitudinal vehicle velocity of at least
**8 km/h within a 150 ms interval**. ΔV is the integral of acceleration over time, so it measures both the
strength and the duration of the force. A short knock with a high peak produces only a small ΔV.

Research on smartphone crash detection follows the same idea. WreckWatch [2] uses the phone's accelerometer
together with speed and acoustic data to reduce false alarms from dropped phones. For harsh braking,
naturalistic driving studies use a longitudinal deceleration threshold; Simons-Morton et al. [3] use events of
0.45 g and above as "elevated g-force" events and show that their rate predicts crash risk.

### 2.2 Video compression and containers

**H.264/AVC** [4] is the most widely supported video codec. Three concepts matter for this project:

- **I-frames (IDR, keyframes)** can be decoded alone. **P-frames** store only the difference from earlier
  frames. A clip must therefore **start at a keyframe**, otherwise the first frames cannot be decoded.
- The bitstream is a sequence of **NAL units** (Network Abstraction Layer). Each starts with the start code
  `00 00 01` and a header byte whose lower 5 bits give the type: 5 = IDR slice, 1 = non-IDR slice,
  7 = SPS, 8 = PPS (sequence/picture parameter sets, needed to start decoding).
- The **GOP length** (distance between keyframes) is a trade-off: short GOPs allow precise cutting but cost
  bitrate. This project uses 30 frames (1 s).

**MPEG-2 Transport Stream (.ts)** [5] is made of small independent 188-byte packets. A file that is cut off by a
power failure can still be played up to the cut. This makes it the right container for continuous recording.
**MP4 (ISO Base Media File Format)** [6] needs an index (the `moov` box) and is not playable if writing stops
before the index is written, but it is what browsers and phones play. The design therefore records `.ts` and
exports clips as MP4. Re-packaging from one container to another without decoding is called **remuxing**
("stream copy") and costs almost no CPU.

### 2.3 Raspberry Pi 4 multimedia pipeline

The Raspberry Pi 4 (Broadcom BCM2711, 4× Cortex-A72) has a camera **ISP** and a hardware **H.264 encoder**
in its VideoCore VI GPU. The Raspberry Pi 5 has no hardware H.264 encoder, which is why the Pi 4 was chosen.
The camera is driven by **libcamera**; the command-line tool `rpicam-vid` [7] can output raw YUV420 frames.
The encoder is exposed to Linux as a **V4L2 memory-to-memory (M2M)** device, which FFmpeg [8] uses through
the `h264_v4l2m2m` encoder. FFmpeg also provides the `drawtext` filter (text rendering), the `segment` muxer
(time-based file splitting) and stream copy.

### 2.4 Sensors and their interfaces

| Sensor | Interface | Key facts used in the design |
|---|---|---|
| MPU-6050 [9] | I²C, address 0x68 | 16-bit accelerometer; ±8 g range gives 4096 LSB/g; on-chip digital low-pass filter (DLPF); all axes can be read in one burst starting at register 0x3B |
| DS3231 [10] | I²C, address 0x68 | Temperature-compensated crystal oscillator (TCXO), ±2 ppm; coin-cell backup keeps time without power |
| NEO-6M [11] | UART, 9600 baud | Sends NMEA 0183 [12] text sentences once per second |

**NMEA 0183** sentences look like `$GPRMC,...*hh`. The two hexadecimal digits after `*` are the XOR of all
characters between `$` and `*`. The **RMC** sentence gives time, validity (A = valid, V = invalid), latitude and
longitude in `ddmm.mmmm` format and speed in knots. The **GGA** sentence gives the number of satellites used.

Both the IMU and the RTC answer at I²C address 0x68, so they cannot share one bus. This conflict drives a
hardware design decision in Section 4.1.

### 2.5 Signal processing for event detection

- **Gravity removal.** An accelerometer at rest measures 1 g (gravity), split across its axes according to its
  orientation. The **dynamic acceleration** is a_dyn = a − g₀, where g₀ is the gravity vector measured during a
  calibration period.
- **ΔV by numerical integration.** With sampling period Δt, ΔV ≈ Σ a_dyn · Δt over the window. At 100 Hz a
  150 ms window holds 15 samples. A **running sum** (add the newest sample, subtract the one leaving the window)
  computes it in constant time.
- **First-order IIR low-pass filter.** y[n] = y[n−1] + α (x[n] − y[n−1]). With α = 0.2 at 100 Hz the cut-off
  frequency is about 3.5 Hz, which removes engine and road vibration but keeps braking, which lasts seconds.
- **Precision and recall.** Recall = TP / (TP + FN) (how many real events were found); precision = TP / (TP + FP)
  (how many alarms were real). Lower thresholds raise recall and lower precision.

### 2.6 Real-time Linux programming

The device runs standard Raspberry Pi OS (Linux), not a real-time OS. Stable timing is achieved with:

- **`CLOCK_MONOTONIC`** – a clock that never jumps when the wall-clock time is corrected by NTP or the RTC;
  all internal timestamps (video frames, IMU samples, GPS records) use it.
- **`clock_nanosleep` with `TIMER_ABSTIME`** – sleeping until an absolute deadline instead of "for 10 ms", so
  timing errors do not accumulate.
- **POSIX threads, mutexes and condition variables** – for concurrency between modules.
- **Pipes and child processes** – the program starts `rpicam-vid` and `ffmpeg` as child processes and connects
  them with pipes, like a shell pipeline, but under program control.

### 2.7 Modelling languages

- **UML 2.5** [13] – use case, deployment, component, class, sequence, state machine and activity diagrams,
  written as text with PlantUML.
- **SystemC** (IEEE 1666) [14] – a C++ library for system-level modelling with simulated time, modules,
  processes and channels. **TLM-2.0** models communication as function calls (`b_transport`) with timing
  annotations instead of signal-level buses.
- **Simulink/Stateflow** [15] – block diagrams for signal processing plus state charts for control logic.

---

## 3. System Analysis

### 3.1 Stakeholders and use cases

| Actor | Goal |
|---|---|
| Driver | Plug in the device and drive; nothing else should be needed |
| Viewer (driver, insurer, police) | Find the clip of an incident, watch it, download it with its GPS track |
| Developer / tester | Change thresholds without recompiling, see logs, run demo mode indoors |

**Main use cases:** record continuously; detect an event and save a clip; browse and play event clips;
browse and play loop segments; download clip, GPX or segment; view device status.

> 📷 **Figure 3.1 – Use case diagram.** Render `models/uml/01_usecase.puml`: run `models/uml/render.sh`
> (needs `sudo apt install plantuml`), or paste the file into https://www.plantuml.com/plantuml and save as PNG.

### 3.2 Functional requirements

| ID | Requirement |
|---|---|
| F1 | Record 1080p30 H.264 continuously into fixed-length segments named by wall-clock time |
| F2 | Delete the oldest segment when free space is low; never delete event clips or the file being written |
| F3 | Sample the accelerometer at 100 Hz and detect crashes and harsh braking |
| F4 | On an event, save a clip with `pre_s` seconds before and `post_s` seconds after; merge events that overlap |
| F5 | Show date, time, speed, position and satellite count on every frame |
| F6 | Export each clip as MP4 playable in a browser, plus a GPX track and a JSON description |
| F7 | Provide a web page to view status, list, play (with seeking) and download clips and segments |
| F8 | Keep correct time without Internet (RTC) |
| F9 | Read all settings from one text configuration file |

### 3.3 Non-functional requirements and constraints

| ID | Requirement | Why |
|---|---|---|
| N1 | No frame loss during recording (≥ 99.5 % of frames) | Evidence must be complete |
| N2 | Detection delay ≤ 200 ms | The pre-event part must contain the impact |
| N3 | Clip contains 15 s ± 1 s before and after | Context of the incident |
| N4 | Recording must not stop because of the IMU, GPS, web page or a slow SD card | The camera is the core function |
| N5 | CPU < 70 %, temperature < 80 °C | The Pi 4 throttles at about 80 °C; a car in the sun is hot |
| N6 | Survive power loss: finished segments stay playable | Power is cut when the engine stops |
| N7 | Runs headless, configured by a text file | No screen or keyboard in a car |

**Resource constraints.** 4 GB RAM, 4 CPU cores at 1.5 GHz, one hardware encoder, the SD card's write speed
(shared by segments and clips), a 5 V/3 A supply, and a single 40-pin header shared by all sensors.

### 3.4 Key design problems

The analysis led to five problems that shaped the design:

1. **How can a clip contain video from before the event was detected?**
   The video must already exist when the event happens. Locking segments on disk (the original plan) gives
   coarse clips (whole 60 s files) and needs re-cutting. Keeping the last seconds of **compressed** video in RAM
   costs only about 1 MB per second at 8 Mbit/s and allows exact clips.
2. **How to avoid false crash alarms?** A peak-g threshold cannot separate a dropped device from a collision
   (measured in Section 6.2: putting the box down gave 5.3 g, a strong shake 4.9 g). A ΔV rule can.
3. **Where to draw the overlay?** Drawing text on the exported clip needs decode + draw + encode, which on the
   Pi slowed the main recording from 30 to about 26 frames/s. Drawing on raw frames **before** the hardware
   encoder needs no decoding at all.
4. **How to keep the 100 Hz loop stable on a non-real-time OS?** Absolute-deadline sleeping on the
   monotonic clock, one short I²C burst read per sample, and a dedicated thread.
5. **How to keep the camera independent of slow consumers?** Disk writes, web requests and clip export must
   never block the thread that reads the camera.

### 3.5 Technology choices

| Decision | Options considered | Choice and reason |
|---|---|---|
| Board | Pi 4, Pi 5, Pi Zero 2 W | **Pi 4**: hardware H.264 encoder (Pi 5 has none), enough CPU for OSD |
| Language | Python (first prototype), C | **C**: deterministic timing, low memory (25 MB process), and the same detector source can be linked into the SystemC model. The Python prototype from weeks 1–4 was kept only as reference |
| Container | MP4, MPEG-TS | **TS for recording** (survives power loss), **MP4 for clips** (browser playback) |
| Pre-event storage | lock segments on disk, RAM ring buffer | **RAM ring buffer** of compressed frames (exact clips, no disk wear) |
| Overlay | on export, subtitles only, before encoder | **Before the encoder** (measured, Section 6.4) |
| Web server | Flask, external server, embedded C library | **Mongoose** [16] embedded in the same program (one binary, no Python) |
| Config file | YAML, JSON, INI | **INI** with the small **inih** parser [17]; easy to read from C, MATLAB and SystemC |

---

## 4. System Design

### 4.1 Hardware design

**Table 4.1 – Components and connections** (physical pin numbers on the 40-pin header)

| Component | Interface | Connection |
|---|---|---|
| Raspberry Pi 4 Model B, 4 GB | – | Raspberry Pi OS Lite 64-bit, headless |
| Camera Module v2 (Sony IMX219, 8 MP) | CSI-2 | Camera connector; mounted upside down, corrected in the ISP (`rotation = 180`) |
| MPU-6050-compatible IMU | I²C bus 1, 0x68 | VCC→1 (3.3 V), SDA→3, SCL→5, GND→9; +X axis points to the front of the vehicle |
| DS3231 RTC | Software I²C bus (GPIO23/24), 0x68 | VCC→17 (3.3 V), SDA→16, SCL→18, GND→20 |
| u-blox NEO-6M GPS | UART `/dev/serial0`, 9600 baud | VCC→4 (5 V), GND→6, GPS TX→10 (Pi RXD), GPS RX→8 (Pi TXD) |
| 5 V fan | – | Red→2, black→14 |
| microSD card | – | 64 GB |
| Power | USB-C | 5 V / 3 A supply or power bank |

**Address conflict.** The IMU and the RTC both use I²C address 0x68. Instead of moving the IMU to 0x69 (which
needs a wire on its AD0 pin), the RTC was moved to a **second, software-driven I²C bus** on GPIO23/24 with the
Linux `i2c-rtc-gpio` device-tree overlay. Linux then treats the DS3231 as the system hardware clock
(`/dev/rtc0`) and reads it at boot. The setup script also disables Bluetooth so that the full UART is free for
the GPS.

> 📷 **Figure 4.1 – Wiring diagram.** Use `docs/wiring_fan.png` (already in the repository).
>
> 📷 **Figure 4.2 – Photo of the assembled device.** Take a photo of the Pi with all modules connected
> (`docs/lap_rap.png` can be used if it shows the final assembly).
>
> 📷 **Figure 4.3 – Deployment diagram.** Render `models/uml/02_deployment.puml`.

### 4.2 Software architecture

The device software is **one process** (`dashcam`) with **seven threads** that controls **three child
processes** connected by pipes.

**Figure 4.4 – Data flow** (redraw as a block diagram for the report)

```
 rpicam-vid ──raw YUV420 1080p30──► ffmpeg #1: drawtext(osd.txt) → h264_v4l2m2m (hardware encoder)
                                         ▲ osd.txt rewritten every second       │ H.264 with OSD
                                         │ by the main thread                    ▼
 ┌──────────────── RECORDER thread ─────────────────────────────────────────────────────┐
 │ (a) copy the byte stream ──► ffmpeg #2: -c copy -f segment ──► loop/seg_*.ts          │
 │ (b) split into frames (H.264 parser) ──► RING BUFFER (last 18 s, in RAM)              │
 └───────────────────────────────────────────────────────────────────────────────────────┘
                                                          ▲ borrows frames
 MPU-6050 ──► IMU thread (100 Hz) ──► detector ──event──► EVENTCLIP thread ──► MP4 + GPX + JSON
 NEO-6M  ──► GPS thread (1 Hz)  ──► telemetry log ───────────────┘ (GPX)       events/evt_*
              └──► speed / position for osd.txt
 STORAGE thread: every 5 s, delete the oldest segment when free space < 15 %
 WEB thread (port 8000): status, lists, playback, downloads ◄──────── phone / laptop
 MAIN thread: start-up, writes osd.txt every second, prints status every 5 s, ordered shutdown
```

**Table 4.2 – Modules**

| Module | Responsibility | Thread |
|---|---|---|
| `main.c` | Start-up, OSD text, status JSON, signal handling, ordered shutdown | main |
| `config.c` | Load `dashcam.ini` with defaults | – |
| `recorder.c` | Start/monitor the camera pipeline, feed segmenter and parser, restart on failure | recorder |
| `h264.c` | Split the H.264 byte stream into access units (frames), mark keyframes | (recorder) |
| `ringbuf.c` | Reference-counted ring buffer of the last 18 s of frames | (shared) |
| `imu.c` | MPU-6050 driver, 100 Hz loop, reconnect on failure | imu |
| `detector.c` | Calibration, gravity tracking, ΔV, braking filter, state machine (hardware-independent) | (imu) |
| `eventclip.c` | Event queue, clip state machine, merging, JSON | eventclip |
| `exporter.c` | MP4 remux, GPX writer | (eventclip) |
| `gps.c` | UART setup, NMEA parsing and logging, fix timeout | gps |
| `telemetry.c` | 10-minute ring of 1 Hz GPS records with a mutex | (shared) |
| `storage.c` | Free-space monitoring and rotation | storage |
| `web.c` | Embedded HTTP server and REST API | web |
| `timeutil.c` | Monotonic and wall-clock time, CPU load and SoC temperature | – |
| `proc.c` | Spawn, pipe, stop child processes | – |

> 📷 **Figure 4.5 – Component diagram.** Render `models/uml/03_component.puml`.
>
> 📷 **Figure 4.6 – Class/structure diagram.** Render `models/uml/04_class.puml`.
> ✏️ It still lists `rtc_temperature()`, which was removed from the code; delete that line before rendering.

**Design principles**

1. **The camera never waits.** The recorder thread only copies bytes and pushes frames. Every slow operation
   (disk, export, web) runs in another thread and reads the ring buffer without holding its lock for long.
2. **Degrade gracefully.** Without an IMU the device still records (no event clips). Without a GPS fix the OSD
   shows "GPS: no fix" and no GPX is written. If a child process dies or the camera sends nothing for 10 s,
   the whole pipeline is restarted after 1 s.
3. **One source of truth.** The detector has no hardware dependency, so the same file runs on the Pi and inside
   the SystemC model. All thresholds come from one INI file read by C, SystemC and MATLAB.
4. **Atomic outputs.** Every file the web page can see (MP4, OSD text, cache) is first written under a temporary
   name and then renamed, so a reader never sees a half-written file. The JSON of a clip is written last,
   so a clip appears in the browser only when it is complete.

### 4.3 Timing design

**Table 4.3 – Rates and time constants**

| Quantity | Value | Reason |
|---|---|---|
| Camera | 30 frames/s, keyframe every 30 frames | 1 s cutting precision |
| IMU sampling | 100 Hz (10 ms) | 15 samples in the 150 ms ΔV window |
| GPS | 1 Hz | NEO-6M default |
| OSD text update | 1 Hz; ffmpeg re-reads the file every 15 frames | Readable, cheap |
| Ring buffer length | pre_s + 3 s = 18 s | 15 s + up to 1 s back to a keyframe + detection delay margin |
| Ring buffer slots | 874 (18 s × 30 frames/s × 1.5 margin, rounded up) | Never full before the age limit |
| Telemetry ring | 600 records (10 min) | Covers any clip, including merged ones |
| Storage check | every 5 s | Segments are 60 s long |
| Web page refresh | every 3 s | Status is "near real time" |

### 4.4 Behavioural design

**Event detector state machine** (Figure 4.7, from `models/uml/07_state_detector.puml`):

```
IDLE ──ΔV ≥ crash_dv──────────────────────────────► EVENT(crash) ──► COOLDOWN
IDLE ──long_f < brake_g──► BRAKE_CANDIDATE ──held ≥ 300 ms──► EVENT(brake) ──► COOLDOWN
                            └── released before 300 ms ──► IDLE
COOLDOWN ──another crash: count as merged, restart 10 s──► COOLDOWN ──10 s elapsed──► IDLE
```

**Event clip writer state machine** (Figure 4.8, from `models/uml/09_state_eventclip.puml`):

```
IDLE ──event──► DUMPING_PRE ──► RECORDING_POST ──end time reached──► EXPORTING ──► IDLE
                                 └── new event: end time = new event + post_s (merge)
```

- **DUMPING_PRE**: find the last keyframe at or before (t_event − pre_s) in the ring buffer and write all frames
  from there to "now" at once.
- **RECORDING_POST**: wait on the ring buffer's condition variable and write each new frame until
  t_end = t_event + post_s. A new event extends t_end, so overlapping events become one longer clip.
- **EXPORTING**: remux to MP4, write GPX and JSON.

> 📷 **Figures 4.7–4.10.** Render `07_state_detector.puml`, `09_state_eventclip.puml`,
> `06_seq_event.puml` (event sequence) and `08_activity_rotation.puml` (storage rotation).
> The recording sequence `05_seq_recording.puml` can go in an appendix if pages are short.

### 4.5 Data and file design

```
~/dashcam_data/
├── loop/seg_YYYYmmdd_HHMMSS.ts     loop segments (rotated)
├── events/evt_YYYYmmdd_HHMMSS_<crash|brake>.mp4 / .gpx / .json   event clips (never auto-deleted)
├── gps/                            raw NMEA logs for later analysis
├── cache/                          MP4 copies of segments made for browser playback (last 10)
├── osd.txt                         one line of OSD text, rewritten every second
├── events.log                      one line per detected event
└── recorder.log                    stderr of the child processes
```

The JSON file of each clip stores: event type, wall-clock time, peak acceleration, ΔV, seconds before and
after, number of frames, and number of merged events.

**Web API** (served by `web.c`):

| Path | Returns |
|---|---|
| `GET /api/status` | JSON: recording state, frames/s, buffer seconds, IMU/GPS state, speed, position, satellites, free space, CPU load and temperature, clock source |
| `GET /api/events` | JSON array of all clip descriptions, newest first, with flags for MP4/GPX availability |
| `GET /api/segments` | JSON array of segment names and sizes |
| `GET /events/<file>` | MP4/GPX/JSON with HTTP Range support (seeking on phones) |
| `GET /play/<segment>.mp4` | Segment remuxed to MP4 on first request, cached (last 10 files) |
| `GET /loop/<file>` | Download of a raw `.ts` segment |
| `GET /` | Static web page (HTML, JavaScript, CSS) |

### 4.6 System models

The prompt requires at least three modelling tools. Each one answers a different question.

**Table 4.4 – Role of each model**

| Model | Question it answers | Content |
|---|---|---|
| UML (9 diagrams) | What are the parts, how do they interact, what states do they have? | Use case, deployment, component, class, 2 sequence diagrams, 2 state machines, 1 activity |
| SystemC / TLM-2.0 | Does the whole pipeline meet its timing (pre/post seconds, clip ready time, buffer size, SD card contention)? | Modules Camera (30 fps, 1 s GOP), ImuSensor, EventDetector, RingBuffer (18 s), EventClipWriter, StorageManager, SdCard (TLM-2.0 target serving one write at a time), Exporter (timing from Pi measurements) |
| Simulink / Stateflow | Is the signal processing correct, and which thresholds balance recall and precision? | MATLAB Function block (calibration, gravity tracking, ΔV, IIR filter) + Stateflow chart of the detector; threshold sweep scripts; sample-by-sample comparison with the C program |

**Key point:** the SystemC model **links the device's `detector.c` and `config.c`** instead of re-implementing
them, and the C code is compiled with `-ffp-contract=off` (no fused multiply-add) so floating-point results are
bit-identical on the x86 laptop and on the ARM Pi. A model that uses the real code cannot drift away from it.

> 📷 **Figure 4.11 – SystemC timing trace.** Open `models/systemc/dashcam_trace.vcd` in GTKWave
> (`sudo apt install gtkwave`), add the detector state, ring-buffer size and clip-writer state signals, and
> take a screenshot around one event.
>
> 📷 **Figure 4.12 – Simulink model.** In MATLAB run `models/simulink/build_event_detector.m`, then screenshot
> the top-level model and the Stateflow chart.

---

## 5. Implementation Details

### 5.1 Development environment and build

- **Target:** Raspberry Pi 4, Raspberry Pi OS Lite 64-bit (Debian 13 "trixie"), GCC, C11 with GNU extensions,
  POSIX threads.
- **Host:** Ubuntu laptop. The program is **cross-compiled** with `aarch64-linux-gnu-gcc` through a CMake
  toolchain file and copied to the Pi with `rsync` (`scripts/deploy.sh`). A native build on the Pi
  (`scripts/build_on_pi.sh`) takes about 16 s.
- **Libraries:** Mongoose 7.24 (embedded HTTP server, GPLv2) and inih r58 (INI parser, BSD-3-Clause), both
  vendored as source in `third_party/`. Run-time tools: `rpicam-vid` and `ffmpeg` from the OS packages.
- **Setup:** `scripts/setup_pi.sh` enables I²C, frees the UART, disables Bluetooth, adds the RTC overlay and
  installs packages.
- **Quality:** compiled with `-Wall -Wextra`; the final tree builds with no new warnings on both compilers.
  Integration tests on the laptop used simulated camera, IMU and GPS inputs with AddressSanitizer enabled.
- **Size:** 15 C modules, about 2,000 lines of C without comments or blank lines, plus about 340 lines of
  HTML/JavaScript/CSS.

> 📷 **Figure 5.1 – Evidence of compiling and running.** Screenshots of (a) the cross-compile output on the laptop,
> (b) `deploy.sh` copying to the Pi, (c) the program's start-up log on the Pi over SSH showing the configuration,
> `[recorder] đang ghi ...` and a `[trạng thái]` line with 30 frames/s. The prompt asks for this evidence.

### 5.2 Configuration (`config.c`)

All parameters live in `config/dashcam.ini`, grouped in sections (`[imu]`, `[detector]`, `[clip]`,
`[recording]`, `[storage]`, `[gps]`, `[web]`, `[log]`). The loader first fills every field with a default, then
lets the inih library call a handler for each `key = value` line, so a missing key keeps its default. Text
values are copied into fixed-size arrays because the parser reuses its line buffer. Numbers accept decimal and
hexadecimal (`addr = 0x68`). A `demo_mode` switch applied after parsing sets 10-second segments, keeps only
10 segments and lowers the crash threshold to 5 km/h for indoor demonstrations.

**Table 5.1 – Main parameters (final values)**

| Parameter | Value | Meaning |
|---|---|---|
| `crash_dv_kmh` / `crash_window_ms` | 8.0 / 150 | Crash: ΔV ≥ 8 km/h within 150 ms (49 CFR 563) |
| `brake_g` / `brake_min_ms` | `[−0.35]` / 300 | Harsh braking: filtered longitudinal acceleration below −0.35 g for ≥ 300 ms |
| `lpf_alpha` | 0.2 | IIR filter for the longitudinal axis (≈ 3.5 Hz cut-off) |
| `cooldown_s` | 10 | Events within 10 s are merged |
| `still_g` / `gravity_tau_s` | 0.05 / 2 | Gravity tracking: stillness tolerance and time constant |
| `calib_s` | 2 | Calibration period at start-up |
| `pre_s` / `post_s` | 15 / 15 | Clip length before/after |
| `width`×`height`@`fps`, `bitrate` | 1920×1080@30, 8 Mbit/s | Video |
| `segment_s` | 60 | Segment length |
| `min_free_percent` | 15 | Rotation threshold (delete until 20 % free) |
| `demo_crash_dv_kmh` | 5.0 | Crash threshold in demo mode |

> ✏️ **Note:** the README and weekly reports state 0.45 g for braking; the configuration now uses 0.35 g
> ("lowered after a motorbike ride test"). Describe this test and its result in Section 6.2, or set the value
> back to −0.45 so that the report, the README and the configuration agree.

### 5.3 Recorder and OSD (`recorder.c`, `main.c`)

The recorder thread starts three child processes through `proc.c` (fork, pipes, exec; each child in its own
process group so Ctrl+C reaches only the main program):

1. **Camera:** `rpicam-vid` outputs raw YUV420 frames at 1920×1080, 30 frames/s. The sensor mode 1640×1232
   is selected so that the full field of view is used and the ISP scales it down; the 180° rotation is also done
   in the ISP at no CPU cost.
2. **OSD + encoder:** `ffmpeg` reads the raw frames, draws one line of text with `drawtext` (white monospace
   text on a half-transparent black box, font size height/24), and encodes with the hardware encoder
   (`h264_v4l2m2m`, 8 Mbit/s, GOP 30). The `dump_extra` bitstream filter repeats SPS/PPS before every
   keyframe, so **every keyframe is a valid starting point** for a clip.
3. **Segmenter:** a second `ffmpeg` only copies the stream into MPEG-TS files of 60 s, named with
   `strftime` (`seg_%Y%m%d_%H%M%S.ts`).

The recorder thread reads the encoded stream in 64 KB blocks, writes each block to the segmenter and also
feeds it to the H.264 parser. It waits for data with `poll()`; if nothing arrives for 10 s (camera stuck) or a
child exits, it stops all three processes and restarts them after 1 s, counting restarts for the web page.

The OSD text is written by the main thread once per second, for example
`2026-12-18 08:30:05 | 42 km/h | 21.00519, 105.84297 | 8 sat`, or `... | GPS: no fix`. It is written to a
temporary file and renamed, so `drawtext` (which re-reads the file every 15 frames) never reads half a line.

> 📷 **Figure 5.2 – OSD on a real frame.** Extract one frame from a clip:
> `ffmpeg -ss 5 -i events/evt_....mp4 -frames:v 1 osd.png` and crop the bottom strip if needed.

### 5.4 H.264 frame splitting (`h264.c`)

The parser accumulates bytes and scans for start codes `00 00 01`. For each NAL unit it reads the type. A new
frame (access unit) begins at an SEI/AUD/SPS/PPS unit (types 6–9) or at a slice whose `first_mb_in_slice` is 0,
which is tested by the first bit of the slice header being 1. When a new frame begins, the previous one is
complete and is passed to a callback with a keyframe flag (set if it contained an IDR slice, type 5). Four-byte
start codes are handled by moving the extra leading zero to the next frame. The buffer grows by doubling, and
already processed bytes are moved to the front.

### 5.5 Ring buffer (`ringbuf.c`)

The ring buffer is an array of pointers to frames. Each frame stores its data, a sequence number (`seq`, always
increasing), its monotonic timestamp, a keyframe flag and a **reference count**.

- **push** (recorder thread) adds a frame and removes frames older than 18 s or beyond capacity.
- **get_from(seq)** (clip writer) returns pointers to all frames with sequence number ≥ seq and increments their
  reference counts, holding the mutex only for this short loop.
- **release** decrements the counts. A frame that has already left the ring but is still referenced is freed only
  when its last reference is released.
- **find_keyframe_before(t)** returns the newest keyframe at or before time t.
- **wait(seq, timeout)** sleeps on a condition variable that uses the monotonic clock until a new frame arrives.

Because the clip writer works on borrowed frames **outside** the lock, a slow SD card can never block the
recorder thread. At 8 Mbit/s the buffer holds about 18 MB.

### 5.6 IMU driver and sampling loop (`imu.c`)

**Initialisation:** open `/dev/i2c-1`, select the device with `ioctl(I2C_SLAVE)`, read `WHO_AM_I` to check that
the chip answers, reset, wake it up, set the sample-rate divider, enable the on-chip DLPF (setting 3, ≈ 44 Hz)
and select ±8 g (4096 LSB/g). **Reading:** one I²C transaction with a repeated start (`I2C_RDWR`) reads the
6 bytes from register 0x3B; each axis is a big-endian signed 16-bit value divided by 4096 to get g.

**Timing:** the loop computes the next deadline as t₀ + n × 10 ms and sleeps with
`clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, ...)`. If the loop falls behind by more than 5 periods
(50 ms, e.g. when the system is very busy), it skips the missed samples and re-synchronises instead of
trying to catch up. Each sample goes to `detector_update()`; an event is
passed to the clip writer.

**Fault handling:** if reads fail continuously for 1 s (loose wire), or all three axes read exactly zero (chip
lost power and woke up in reset state), the IMU is marked as failed on the web page and the thread tries to
reopen it every 5 s. After reconnection the existing gravity calibration is kept. The all-zero check matters:
a reset chip returns 0 g on all axes, which looks like a sudden loss of 1 g and would produce a false ΔV of
about 5.3 km/h within 150 ms.

### 5.7 Event detection algorithm (`detector.c`)

The detector is pure C with no I/O. For every sample (t, ax, ay, az):

1. **Calibration (first 2 s):** average 200 samples to obtain the gravity vector g₀, which also absorbs the
   sensor's offset. The device must be still during this time.
2. **Gravity tracking:** if the device is still (| |a| − |g₀| | < 0.05 g and the change from the previous
   sample < 0.05 g), g₀ moves slowly toward a with time constant 2 s. This corrects the error after the box has
   been turned: the residual dropped from about 0.4 g to about 0.02 g in tests.
3. **Signals:**
   - dynamic acceleration a_dyn = a − g₀;
   - **ΔV** = |Σ a_dyn over the last 15 samples| × 9.81 m/s² × 0.01 s × 3.6, in km/h, using a running sum
     per axis (add the new sample, subtract the oldest);
   - **long_f**: the component of a_dyn along the vehicle's forward axis (`long_axis`, `long_sign`), smoothed
     with the IIR filter (α = 0.2).
4. **State machine** (Section 4.4): a crash fires immediately when ΔV ≥ 8 km/h; braking fires when long_f
   stays below the braking threshold for 300 ms; after an event the detector enters a 10 s cooldown in which
   further crashes are counted as merged.

The detector reports for each event its type, time, peak acceleration and ΔV. Detection delay for a crash is
0–30 ms after the threshold is reached (limited by the sampling period and the window); for braking it is
300 ms plus filter delay by design.

> 📷 **Figure 5.3 – Detector signals on real data.** Plot |a|, ΔV and long_f against time for
> `models/data/imu_real_labeled.csv` with the crash threshold drawn as a line and events marked. Either run the
> Simulink script `run_event_detector.m` in MATLAB, or plot `models/systemc/detector_trace.csv` with any tool.

### 5.8 Event clip writer and exporter (`eventclip.c`, `exporter.c`)

`eventclip_trigger()` is called from the IMU thread; it only logs the event and pushes it into a small queue,
so the 100 Hz loop is never delayed. The clip thread runs the state machine of Section 4.4 and writes frames to
`evt_<time>_<type>.h264`. The file name uses the wall-clock time **at the event**. When events are merged, the
clip type becomes "crash" if any merged event was a crash, and the strongest peak is kept.

Export uses `ffmpeg -c copy -movflags +faststart`, which only repackages the stream (no decoding) and moves the
MP4 index to the beginning of the file so the browser can start playback and seek immediately. The output is
written to a temporary file and renamed. The GPX file contains the valid GPS points from the telemetry ring
within the clip's time range. The `.h264` file is deleted after a successful export and kept if export fails
(for example, when the card is full).

### 5.9 GPS reader and telemetry (`gps.c`, `telemetry.c`)

The UART is opened in raw mode with `termios` (9600 baud, 8N1, no flow control). Bytes are assembled into lines;
each line is checked for length and checksum. RMC sentences give validity, position and speed
(knots × 1.852 = km/h); GGA sentences give the satellite count. Both `$GP` (GPS only, NEO-6M) and `$GN`
(multi-constellation) talkers are accepted. Coordinates in `ddmm.mmmm` are converted to decimal degrees
(dd + mm.mmmm/60). Each RMC sentence produces one telemetry record (monotonic time, wall-clock time, fix flag,
position, speed). If no RMC arrives for 3 s (disconnected wire), the fix is cleared so the OSD shows
"GPS: no fix" instead of a frozen speed. Raw NMEA is also logged to `gps/` for analysis after a drive.

### 5.10 Storage rotation (`storage.c`)

Every 5 s the thread lists `seg_*.ts` files. Because names contain the timestamp, alphabetical order is
chronological order. The newest file and any file modified in the last 10 s are never touched (protection
against the wall clock being set backwards). When free space falls below 15 %, the oldest segments are deleted
until 20 % is free; the gap between the two thresholds (hysteresis) avoids deleting one file at a time.
Event clips are in a different directory and are never deleted automatically.

### 5.11 Web clip browser (`web.c`, `web/`)

The Mongoose event loop runs in its own thread. Status comes from a callback into `main.c` that formats the
current values as JSON. Static files and data files are served with Mongoose's file server, which handles HTTP
Range requests (needed for seeking on mobile browsers) and rejects `../` paths. Segment names in `/play/` are
validated against the exact pattern `seg_dddddddd_dddddd`. Because browsers cannot play `.ts` files, the first
request for a segment remuxes it to MP4 in `cache/` (0.6–1.7 s) and later requests reuse it; a segment that is
still being written is refused with HTTP 409.

The page is a single HTML file with plain JavaScript (no framework). It polls the three APIs every 3 s and
redraws a list only when its content changed, so a playing video is not interrupted. It shows six status cards
(recording, IMU, GPS, storage, clock source, CPU), an event-clip tab and a loop-segment tab grouped by day, and
an in-page player. The layout adapts from 6 to 3 to 2 columns on phones.

> 📷 **Figure 5.4 – Web page on a laptop** and **Figure 5.5 – on a phone.** Take screenshots with an event clip
> playing (phone: press power + volume-down). Show the status cards with GPS fix if possible.

### 5.12 Main program, start-up and shutdown (`main.c`)

Start-up order: load the configuration → create data directories → write the first OSD line → install signal
handlers (SIGINT, SIGTERM, SIGHUP; SIGPIPE ignored so a dead ffmpeg causes an error return instead of killing
the program) → create the ring buffer and telemetry log → start recorder, clip writer, storage, IMU, GPS and
web threads (web last, because its status callback reads all modules). The main loop rewrites the OSD text every
second and prints a status line every 5 s.

On a stop signal, modules stop in an order that loses no data: IMU and GPS first (no new events or records),
then the web server, then the recorder (the segmenter finishes the last segment), then the ring buffer is
closed to wake the clip writer, which finishes any clip in progress with the frames it has, then storage, and
finally the ring buffer memory is freed.

### 5.13 Time handling (`timeutil.c`)

Two clocks are used on purpose. The **monotonic clock** timestamps frames, IMU samples and GPS records, so they
can be compared even if the wall clock changes. The **wall clock** (from the DS3231 at boot, corrected by NTP
when Internet is available) is used only for file names and the OSD. The web page shows whether the clock has
been synchronised by NTP (`adjtimex`), and the CPU card shows the SoC temperature and CPU load read from
`/sys/class/thermal` and `/proc/stat`.

### 5.14 Evolution of the implementation

| Week | Main change | Reason |
|---|---|---|
| 1–4 | Python prototype (picamera2, Flask), all sensors tested, first models | Fast bring-up |
| 5 | Rewrite in C; IMU driver, 100 Hz loop, detector shared with SystemC; ΔV crash rule | Timing stability, shared code with the model |
| 6 | Recorder, ring buffer, clip writer, exporter, GPS, web server in C; tests on the Pi | Complete the three work packages |
| 7 | OSD moved before the encoder; overlay-on-export removed; code review, clean-up and bug fixes; documentation | Export slowed recording to 26 frames/s; simpler and faster design |

---

## 6. Testing Results

> ✏️ **Note:** most measurements below were taken on earlier builds (weeks 5–6, and the OSD benchmark in
> week 7). The final cleaned-up build has been tested only on the laptop so far. Re-run at least T10, T12,
> T14 and T15 (and ideally T17–T20) on the Pi with the final build, then update the numbers and the
> "Build" column.

### 6.1 Test overview

**Table 6.1 – Test list**

| ID | Test | Method | Result |
|---|---|---|---|
| T1 | Cross-compiled program runs on the Pi | Build on laptop, run on Pi | **Pass** |
| T2 | IMU at rest ≈ 1 g | 3000 samples (30 s) at rest | **Pass** – mean 0.957 g, std 0.003 g; after calibration, dynamic acceleration 0.005 g mean (max 0.05 g) |
| T3 | 100 Hz loop timing | 6000 periods (1 min) | **Pass** – mean 10.000 ms, jitter 9 µs (std), min 9.90 ms, max 10.10 ms; 0 missed periods, 0 read errors |
| T4 | Same detector result on laptop and Pi | Same input file on both | **Pass** – identical events; all internal signals of 12,000 samples bit-identical |
| T5 | Live detection on the Pi (shake, tap, pick up/put down) | 102 s labelled recording | See Section 6.2 |
| T6 | RTC keeps time without power | 14 min unpowered, compare with NTP | **Pass** – 0.4 s difference |
| T7 | SystemC events = device events | Same CSV into both | **Pass** – reference data 2/2, real data 3/3 identical (times and peaks) |
| T8 | GPS NMEA valid | Indoor reception | **Pass** – valid RMC/GGA sentences |
| T9 | GPS outdoor fix | Outdoor test | **Pass** – fix with 6 satellites `[add time to first fix, speed check]` |
| T10 | Continuous recording | Frame count per segment | **Pass** – 30.0 frames/s, keyframe every 30 frames, 0 restarts |
| T11 | Rotation keeps event clips | Demo mode (10 segments kept) | **Pass** – exactly 10 segments kept, clips untouched |
| T12 | Clip has 15 s before/after | Measure clip timestamps | **Pass** – 15.05 s before, 15.01 s after (902 frames); two events 7 s apart merged into one 37.5 s clip |
| T13 | OSD visible and correct | Inspect frames | **Pass** – time, speed, position visible on real video |
| T14 | Clip browser on phone and laptop | Manual | **Pass** – status, play, seek, download; segment playback 1.7 s first time, 0.6 s cached |
| T15 | 30-minute stability | Continuous run | **Pass** – 29 min, average 29.99 frames/s, 0 restarts, 0 errors, 0 false events at rest, 25 MB memory, 31 °C |
| T16 | Auto-start on power-up | – | **Not implemented** (team decision: manual start, see Section 7) |
| T17 | 1-hour run: CPU, RAM, temperature, dropped frames | `[ ]` | `[ ]` |
| T18 | Precision/recall/delay with final thresholds | `[20 shakes/taps + 20 handling actions]` | `[ ]` |
| T19 | Pre-buffer offset and event-to-MP4 time | Clip JSON + log | `[Week 7 measurement: 15.25 s / 15.01 s, ready after ≈ 16 s – add more samples]` |
| T20 | Sudden power-off | `[5 times, one right after an event]` | `[ ]` |

> 📷 **Figure 6.1 – Terminal evidence.** Screenshot of the status lines during T15 (frames/s, restarts,
> buffer seconds) and of `>>> SỰ KIỆN ...` lines in the log when an event is detected.

### 6.2 Event detection

**Peak-g rule (week 5, threshold 2.5 g), 102 s real recording:**

| Action | Peak | Detected |
|---|---|---|
| Shaking | 2.9 g | Yes |
| Tapping | 10.7 g | Yes |
| Putting the box down hard | 5.3 g | Yes (**false alarm**) |

Recall 2/2, precision 2/3. A strong shake (4.9 g) produced a lower peak than putting the box down, so no peak
threshold can separate them. A threshold sweep from 1.5 to 4.0 g confirmed this: 1.5–2.5 g gave one false
alarm and ≥ 3.0 g gave two.

**ΔV rule (final), same recording and reference scenario:**

| Data | Result |
|---|---|
| Synthetic reference scenario (SystemC and C) | Braking detected 340 ms after onset (300 ms by design + filter); crash (6 g, 100 ms) detected after 30 ms; a short 6.7 g knock correctly ignored; 0 false alarms; SystemC and C identical |
| Real recording, 8 km/h (vehicle setting) | Shaking detected; hard put-down **not** reported (false alarm removed); taps not reported (a tap does not change speed) |
| Real recording, sweep 4–12 km/h | 5 km/h detects shakes and taps with no false alarm (recall 100 %, precision 100 %) → used as demo setting |

**Discussion.** The ΔV rule removed the false alarm because putting a box down produces a high but very short
force, so its integral over 150 ms is small. Taps are correctly ignored in vehicle mode for the same reason.
Harsh braking cannot be produced indoors; `[describe the motorbike/car braking test: speed, number of brakes,
detections, the reason for changing the threshold to −0.35 g]`.

> 📷 **Figure 6.2 – Threshold sweep.** Recall/precision versus crash threshold, from `sweep_thresholds.m`
> (Simulink part) or from the C sweep results in the week 5 report.

### 6.3 Recording and clips

- **Frame rate:** 30.0 frames/s with a keyframe every 30 frames; average bitrate 7.85 Mbit/s for an 8 Mbit/s
  target (measured with a frame-counting tool on the encoder output).
- **Pre/post accuracy:** 15.05 s / 15.01 s (T12). The pre-event part is always slightly longer than 15 s
  because the clip starts at the keyframe at or before t − 15 s (0–1 s earlier).
- **Merging:** two events 7 s apart produced one 37.5 s clip: 15.1 s before the first, 15 s after the second.
- **Time to watch:** the clip is complete 15 s after the event (it must wait for the post-event part) and the MP4
  is ready about 0.7 s later, so a clip appears in the browser **about 16 s after the event**.

> 📷 **Figure 6.3 – Clip timeline.** Draw a time axis: event at t, keyframe at t − 15.05 s, end at t + 15.01 s,
> MP4 ready at t + 15.7 s. Optionally include `ffprobe` output showing duration and frame count.

### 6.4 Overlay design decision (measured)

**First design (overlay drawn when exporting the clip), 30 s clip:**

| Export option | Loop recording during export | Export time |
|---|---|---|
| 1080p | 25.6–26.1 frames/s | 28 s |
| 1080p, low priority, real-time input speed | 26.8–28.5 frames/s | 30 s |
| 720p, low priority, real-time input speed | 29.8–30.2 frames/s | 30 s |
| Hardware decoding | 30.0 frames/s | 110 s |

**Final design (OSD drawn before the hardware encoder), 5 minutes each (9000 frames):**

| Configuration | CPU (whole system) | Frames delivered | Temperature |
|---|---|---|---|
| 1080p, no OSD | 5.6 % | 99.9 % | – |
| 720p with OSD | 9.4 % | 8995/9000 | – |
| **1080p with OSD (chosen)** | **17 %** | **8986/9000 (99.8 %)** | **≤ 41 °C (with fan)** |

The final design keeps full 1080p30 recording, puts the OSD on every segment (not only on clips), and removes
re-encoding from export, so clips are ready in about 16 s instead of 45–60 s. Most of the 17 % CPU is the
`drawtext` ffmpeg process (≈ 64 % of one core).

### 6.5 Model validation

**Table 6.2 – SystemC model vs. measurements on the Pi**

| Quantity | SystemC model | Measured on Pi |
|---|---|---|
| Seconds before the event | 15.03–15.32 s (keyframe offset 0.03–0.32 s) | 15.05 s, 15.12 s |
| Seconds after the event | 15.00–15.01 s | 15.01 s |
| MP4 ready after the event | 15.7 s | 15.7 s |
| Ring buffer memory | 18.1 MB | 18.0 MB |
| Events (reference scenario) | 2 of 2, 0 false alarms | 2 of 2, 0 false alarms |

The model also showed the longest SD-card wait (1159 ms) when a segment write and a clip write compete,
which confirms that the ring buffer must decouple the camera from the card.

`[Add the Simulink results: Stateflow output vs. C output sample by sample, and the sweep figure.]`

### 6.6 Resource usage summary

| Metric | Value | Requirement |
|---|---|---|
| CPU (recording 1080p30 with OSD) | 17 % | < 70 % ✔ |
| Process memory | 25 MB (+ 18 MB ring buffer data) | – |
| SoC temperature | 31–41 °C with heatsink and fan | < 80 °C ✔ |
| Frames delivered | 99.8 % (5 min OSD benchmark); 29.99 frames/s average over 29 min | ≥ 99.5 % ✔ |
| Detection delay | 0–30 ms (crash), 300–340 ms (braking, by design) | ≤ 200 ms for crash ✔ |
| Storage | ≈ 3.6 GB/hour at 8 Mbit/s | rotation keeps ≥ 15 % free ✔ |

---

## 7. Limitations and Future Work

### 7.1 Limitations

**Validation**
- The device was not installed in a car. Crash detection was validated with shaking and tapping indoors, and
  braking `[only on a motorbike]`. The thresholds come from car studies and need validation on the target vehicle.
- Some results were measured on earlier builds; the final build still needs a full test run on the Pi (see the
  note at the start of Section 6). Long runs (1 hour, T17) and power-loss tests (T20) are `[pending]`.

**Detection algorithm**
- **ΔV uses all three axes**, while 49 CFR 563 defines the trigger on the longitudinal axis. Strong vertical
  shocks (deep potholes) could therefore count as crashes.
- **Gravity tracking** assumes that "still" means |a| ≈ |g₀|. A steady, gentle deceleration (below about 0.3 g)
  can pass this test and be partly absorbed into the gravity estimate.
- **Calibration** assumes the device is still for the first 2 s; there is no check, so starting while driving
  gives a wrong g₀.
- During the 10 s cooldown, braking events are ignored and further crashes are only counted, not used to extend
  the clip.
- The IMU board answers `WHO_AM_I = 0x74` (a compatible chip, not a genuine MPU-6050). On this chip family the
  accelerometer filter is set in a different register (0x1D), so the configured 44 Hz DLPF may only affect the
  gyroscope. This has not been measured.

**System**
- **Power loss:** finished segments survive (MPEG-TS), but a clip being exported when power is cut can leave an
  empty MP4 and a leftover `.h264` file; there is no recovery at start-up and no safe-shutdown hardware.
- **No auto-start:** the program is started manually over SSH (a team decision for the demo; a systemd service
  file was written earlier and removed).
- **Security:** the web server has no login and no HTTPS; anyone on the same network can watch the videos and
  see the positions.
- **Web thread:** remuxing a segment for playback runs inside the web thread, so the page is unresponsive for
  0.6–1.7 s during that time. Some status values are read by the web thread without locks (display only).
- Event clips are never deleted automatically, so the card can eventually fill up with clips.
- Single camera, no audio, no live view in the final build.

### 7.2 Future work

| Priority | Work item |
|---|---|
| High | Test in a real car: harsh braking at several speeds, potholes and speed bumps; tune `brake_g` and validate the crash rule; compare GPS speed with the speedometer |
| High | Longitudinal-only ΔV option, stillness check during calibration, braking allowed during cooldown |
| High | Start-up recovery of interrupted exports; supercapacitor/UPS HAT for safe shutdown; systemd auto-start |
| Medium | **Live view:** stream the already-encoded H.264 frames from the ring buffer to the browser over a WebSocket (no second encode). A prototype was built and tested on the laptop (30 frames/s, keyframe resynchronisation for slow viewers) but was left out of the final build to keep the scope stable |
| Medium | Web login and HTTPS; Wi-Fi access point mode on the Pi |
| Medium | Use GPS speed to confirm braking events and to set the wall clock when there is no Internet |
| Low | Machine-learning classification of IMU events (crash / braking / pothole / door) to reduce false alarms |
| Low | Object detection on a low-resolution second camera stream for forward-collision warning (e.g. with a Coral USB accelerator) |
| Low | Parking mode, rear/cabin camera, 4G upload of crash clips |

---

## 8. Conclusion

The project delivered a working smart dashcam on a Raspberry Pi 4 that meets all three work packages of
Project #6. Video is recorded continuously at 1080p30 with the hardware H.264 encoder, stamped with time,
speed and position before encoding, and rotated on the SD card. Crashes are detected with a ΔV rule taken from
the EDR regulation, and harsh braking with a filtered deceleration rule. Thanks to an 18-second
reference-counted ring buffer of compressed frames, each event produces an exact 15 s + 15 s clip without
re-encoding, ready on a phone about 16 seconds after the event.

Three engineering lessons came out of the work. First, **measuring before deciding** changed two major designs:
the overlay moved in front of the encoder after export was shown to slow recording, and the crash rule changed
from peak-g to ΔV after real data showed a false alarm that no peak threshold could remove. Second,
**decoupling** the camera from every slow consumer through the ring buffer is what makes the system reliable on a
non-real-time operating system. Third, **sharing one implementation** of the detector between the device and the
SystemC model, with one shared configuration file, made the models a trustworthy tool instead of a separate
drawing: the model predicted the clip timing and buffer size within a few hundredths of a second and 0.1 MB of the
measurements.

The main remaining work is validation in a real vehicle and protection against power loss during export.

---

## References

> ✏️ **Note:** check each reference (title, year, pages, access date) before submitting, and keep only the ones
> cited in the text. IEEE style is used.

[1] U.S. National Highway Traffic Safety Administration, "Event Data Recorders," *Code of Federal Regulations*,
Title 49, Part 563. [Online]. Available: https://www.ecfr.gov/current/title-49/subtitle-B/chapter-V/part-563

[2] J. White, C. Thompson, H. Turner, B. Dougherty, and D. C. Schmidt, "WreckWatch: Automatic traffic accident
detection and notification with smartphones," *Mobile Networks and Applications*, vol. 16, no. 3, pp. 285–303,
2011.

[3] B. G. Simons-Morton, Z. Zhang, J. C. Jackson, and P. S. Albert, "Do elevated gravitational-force events
while driving predict crashes and near crashes?," *American Journal of Epidemiology*, vol. 175, no. 10,
pp. 1075–1079, 2012.

[4] ITU-T, *Recommendation H.264: Advanced video coding for generic audiovisual services*, Geneva, Switzerland.

[5] ISO/IEC 13818-1, *Information technology – Generic coding of moving pictures and associated audio
information: Systems* (MPEG-2 Transport Stream).

[6] ISO/IEC 14496-12, *Information technology – Coding of audio-visual objects – Part 12: ISO base media file
format*.

[7] Raspberry Pi Ltd., "Camera software (rpicam-apps)," Raspberry Pi Documentation. [Online]. Available:
https://www.raspberrypi.com/documentation/computers/camera_software.html

[8] FFmpeg Project, "FFmpeg Filters Documentation" and "FFmpeg Formats Documentation" (drawtext filter, segment
muxer, h264_v4l2m2m). [Online]. Available: https://ffmpeg.org/documentation.html

[9] InvenSense Inc., *MPU-6000 and MPU-6050 Product Specification*, Rev. 3.4, and *MPU-6000 and MPU-6050
Register Map and Descriptions*, Rev. 4.2.

[10] Maxim Integrated, *DS3231 Extremely Accurate I²C-Integrated RTC/TCXO/Crystal*, datasheet.

[11] u-blox AG, *NEO-6 u-blox 6 GPS Modules Data Sheet*, GPS.G6-HW-09005.

[12] National Marine Electronics Association, *NMEA 0183 Standard for Interfacing Marine Electronic Devices*.

[13] Object Management Group, *OMG Unified Modeling Language (UML)*, Version 2.5.1, 2017.

[14] IEEE, *IEEE Standard for Standard SystemC Language Reference Manual*, IEEE Std 1666-2023.

[15] The MathWorks, Inc., "Stateflow User's Guide" and "Simulink Documentation." [Online]. Available:
https://www.mathworks.com/help/stateflow/

[16] Cesanta Software, "Mongoose – Embedded Web Server / Networking Library," version 7.24. [Online]. Available:
https://github.com/cesanta/mongoose

[17] B. Hoyt, "inih – Simple .INI file parser in C." [Online]. Available: https://github.com/benhoyt/inih

[18] Topografix, "GPX 1.1 Schema Documentation." [Online]. Available: https://www.topografix.com/GPX/1/1/

[19] The Linux man-pages project, `clock_nanosleep(2)`, `termios(3)`, `poll(2)`; Linux kernel documentation,
"Implementing I2C device drivers in userspace" (i2c-dev).

---

## Appendix A – Figure checklist

| Figure | Source / how to obtain |
|---|---|
| 3.1 Use case | `models/uml/01_usecase.puml` → `render.sh` or plantuml.com |
| 4.1 Wiring | `docs/wiring_fan.png` |
| 4.2 Device photo | Phone photo of the assembled device (`docs/lap_rap.png` if suitable) |
| 4.3 Deployment | `models/uml/02_deployment.puml` |
| 4.4 Data flow | Redraw the ASCII diagram in Section 4.2 (draw.io / PowerPoint) |
| 4.5 Component | `models/uml/03_component.puml` |
| 4.6 Class | `models/uml/04_class.puml` (remove `rtc_temperature` first) |
| 4.7–4.10 Behaviour | `07_state_detector`, `09_state_eventclip`, `06_seq_event`, `08_activity_rotation` |
| 4.11 SystemC trace | `models/systemc/dashcam_trace.vcd` in GTKWave |
| 4.12 Simulink | Screenshot after `build_event_detector.m` |
| 5.1 Build and run evidence | Terminal screenshots: cross-compile, deploy, start-up log on the Pi |
| 5.2 OSD | `ffmpeg -ss 5 -i <clip>.mp4 -frames:v 1 osd.png` |
| 5.3 Detector signals | `run_event_detector.m` or plot `detector_trace.csv` |
| 5.4–5.5 Web UI | Laptop and phone screenshots |
| 6.1 Terminal evidence | Status lines and event lines from a test run |
| 6.2 Threshold sweep | `sweep_thresholds.m` output |
| 6.3 Clip timeline | Hand-drawn timeline + `ffprobe` output |
| GPX on a map | Open an event `.gpx` in https://gpx.studio and screenshot (outdoor clip) |
