/* config.h – đọc config/dashcam.ini (bằng thư viện inih)
 *
 * VÌ SAO CÓ FILE CẤU HÌNH: các con số hay phải chỉnh (ngưỡng va chạm, độ phân giải, cổng web, thư mục lưu...)
 * nằm trong file chữ config/dashcam.ini thay vì viết cứng trong code. Muốn đổi thì sửa file ini rồi chạy lại
 * chương trình, KHÔNG cần biên dịch lại.
 *
 * File ini trông thế này (mục trong [ ], mỗi dòng tên = giá trị, sau dấu ; là ghi chú):
 *     [imu]
 *     addr    = 0x68     ; MPU-6050
 *     range_g = 8
 *
 * CÁCH DÙNG (main.c, và mô hình SystemC models/systemc/dashcam_model.cpp):
 *     config_defaults(&cfg);          // 1. điền giá trị mặc định cho MỌI mục
 *     config_load(&cfg, "...ini");    // 2. đọc file, dòng nào có thì ghi đè lên mặc định
 *     config_print(&cfg);             // 3. in ra màn hình để kiểm tra
 * Sau đó mỗi module nhận con trỏ const config_t * (chỉ đọc) và tự lấy trường mình cần.
 * Nhờ bước 1, file ini thiếu dòng nào (hoặc không có file) thì chương trình vẫn chạy với giá trị mặc định.
 */
// include guard: xem giải thích ở gps.h
#ifndef CONFIG_H
#define CONFIG_H

#include "detector.h" // cần kiểu detector_params_t cho trường det

// để file C++ (mô hình SystemC) gọi được các hàm C này: xem giải thích ở detector.h
#ifdef __cplusplus
extern "C" {
#endif

/*
 * config_t – toàn bộ cấu hình, mỗi trường ứng với một dòng trong dashcam.ini.
 * Các dòng chú thích [imu], [detector]... cho biết trường nằm ở mục nào trong file ini. Ở cuối mỗi dòng: file nào dùng.
 * Biến thật là app.cfg trong main.c; các module giữ con trỏ tới nó.
 */
typedef struct {
    /* [imu] */
    int imu_bus, imu_addr, imu_range_g, imu_dlpf;
    // bus: số cổng I²C (1 -> /dev/i2c-1); addr: địa chỉ chip (0x68); range_g: dải đo ±g; dlpf: bộ lọc trong chip.
    // Dùng ở: imu.c imu_open()
    /* [detector] (+ imu rate_hz, calib_s) */
    detector_params_t det; // các ngưỡng phát hiện (struct ở detector.h). rate_hz, calib_s ghi ở mục [imu] nhưng cất ở đây.
                           // Dùng ở: imu.c (đưa cho detector_init), main.c (crash_dv_kmh lên web)
    double demo_crash_dv_kmh; // ngưỡng va chạm khi demo_mode = 1 (lắc tay khó đạt 8 km/h). config_load chép vào det.crash_dv_kmh
    /* [clip] */
    double pre_s, post_s; // số giây lấy TRƯỚC và SAU sự kiện cho mỗi clip (15 / 15). Dùng ở: eventclip.c, main.c (cỡ bộ đệm)
    /* [recording] */
    int width, height, fps, bitrate, segment_s, demo_mode;
    // width x height: độ phân giải video (1920 x 1080); fps: khung/giây (30); bitrate: bit/giây sau nén (8 000 000 = 8 Mbit/s);
    // segment_s: mỗi file trong loop/ dài bao nhiêu giây (60); demo_mode: 1 = chế độ demo trong phòng.
    // Dùng ở: recorder.c (camera, ffmpeg), eventclip.c (fps), main.c
    char data_dir[256]; // thư mục lưu mọi dữ liệu (/home/pi/dashcam_data): loop/, events/, gps/, osd.txt.
                        // Mảng char cố định 256 byte: đường dẫn dài hơn sẽ bị cắt
    int rotation;           /* 0 hoặc 180: lật ảnh trong ISP camera (không tốn CPU) */ // ISP = bộ xử lý ảnh trong chip Pi
    char camera_mode[32];   /* chế độ cảm biến cho rpicam-vid, vd 1640:1232 (đủ góc nhìn) */
    /* [storage] */
    int min_free_percent; // thẻ trống dưới mức này (%) thì storage.c xóa segment cũ nhất (15)
    /* [gps] */
    char gps_device[64]; // cổng UART nối GPS (/dev/serial0). Dùng ở: gps.c
    int gps_baud;        // tốc độ UART (9600). Dùng ở: gps.c
    int gps_log;            /* 1 = ghi NMEA thô vào data_dir/gps/ */
    /* [web] */
    int web_port;          // cổng máy chủ web (8000) -> mở http://<ip-của-pi>:8000 trên điện thoại
    char web_static[256];  // thư mục chứa index.html, app.js, style.css ("web", tính từ thư mục đang đứng khi chạy)
    /* [log] */
    char events_log[256];  // file nhật ký sự kiện, mỗi sự kiện 1 dòng. Dùng ở: eventclip.c
} config_t;

// điền giá trị mặc định cho mọi trường (gọi TRƯỚC config_load)
void config_defaults(config_t *c);
/* Đọc file ini đè lên giá trị hiện có. Trả 0 nếu thành công, khác 0 nếu lỗi (in lý do ra stderr). */
// (khác 0: -1 = không mở được file; số dương = số dòng đầu tiên bị lỗi – các dòng đúng khác vẫn được dùng)
int config_load(config_t *c, const char *path);
// in các cài đặt IMU và detector ra màn hình. const = hàm chỉ đọc, không sửa *c
void config_print(const config_t *c);

#ifdef __cplusplus
}
#endif
#endif // hết include guard
