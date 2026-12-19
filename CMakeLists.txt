cmake_minimum_required(VERSION 3.16)
project(smart_dashcam C)

# Build cho Pi (cross-compile trên laptop):
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64.cmake && cmake --build build
# -> build/dashcam  (chép lên Pi bằng scripts/deploy.sh)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# -ffp-contract=off: không gộp nhân-cộng (FMA) -> detector cho kết quả số giống hệt mô hình SystemC
add_compile_options(-Wall -Wextra -ffp-contract=off)

find_package(Threads REQUIRED)

# thư viện bên thứ ba
add_library(inih STATIC third_party/inih/ini.c)
target_include_directories(inih PUBLIC third_party/inih)
target_compile_definitions(inih PUBLIC INI_MAX_LINE=512)

add_library(mongoose STATIC third_party/mongoose/mongoose.c)   # GPLv2 – máy chủ web nhúng
target_include_directories(mongoose PUBLIC third_party/mongoose)
target_compile_options(mongoose PRIVATE -w)

# chương trình dashcam
add_executable(dashcam
  src/main.c
  src/config.c      # đọc config/dashcam.ini
  src/detector.c    # phát hiện va chạm / phanh gấp (dùng chung với mô hình SystemC)
  src/imu.c         # MPU-6050 qua I²C
  src/gps.c         # GPS NMEA qua UART (hoặc phát lại file log)
  src/telemetry.c   # nhật ký GPS 1 Hz: giờ, tốc độ, tọa độ
  src/timeutil.c    # đồng hồ monotonic, giờ thực, nhiệt độ RTC
  src/recorder.c    # rpicam-vid -> ffmpeg segment + bộ đệm vòng
  src/h264.c        # tách luồng H.264 thành khung
  src/ringbuf.c     # bộ đệm vòng 18 s trong RAM
  src/eventclip.c   # ghi clip 15 s trước + 15 s sau
  src/exporter.c    # xuất MP4 + GPX
  src/storage.c     # xoay vòng thẻ nhớ
  src/web.c         # clip browser (Mongoose)
  src/proc.c)       # chạy tiến trình con
target_link_libraries(dashcam inih mongoose Threads::Threads m)
