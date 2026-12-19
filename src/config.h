/* config.h – đọc config/dashcam.ini (bằng thư viện inih) */
#ifndef CONFIG_H
#define CONFIG_H

#include "detector.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* [imu] */
    int imu_bus, imu_addr, imu_range_g, imu_dlpf;
    /* [detector] (+ imu rate_hz, calib_s) */
    detector_params_t det;
    double demo_crash_dv_kmh;
    /* [clip] */
    double pre_s, post_s;
    /* [recording] */
    int width, height, fps, bitrate, segment_s, demo_mode;
    char data_dir[256];
    int rotation;           /* 0 hoặc 180: lật ảnh trong ISP camera (không tốn CPU) */
    char camera_mode[32];   /* chế độ cảm biến cho rpicam-vid, vd 1640:1232 (đủ góc nhìn) */
    /* [storage] */
    int min_free_percent;
    /* [gps] */
    char gps_device[64];
    int gps_baud;
    char gps_replay[256];   /* file NMEA phát lại (demo trong phòng); rỗng = GPS thật */
    int gps_log;            /* 1 = ghi NMEA thô vào data_dir/gps/ */
    /* [web] */
    int web_port;
    char web_static[256];
    /* [log] */
    char events_log[256];
} config_t;

void config_defaults(config_t *c);
/* Đọc file ini đè lên giá trị hiện có. Trả 0 nếu thành công, khác 0 nếu lỗi (in lý do ra stderr). */
int config_load(config_t *c, const char *path);
void config_print(const config_t *c);

#ifdef __cplusplus
}
#endif
#endif
