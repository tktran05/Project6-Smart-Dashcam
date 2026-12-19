/*
 * gps.h – đọc GPS NEO-6M / NEO-M8N qua UART (NMEA 0183), hoặc PHÁT LẠI file log NMEA (demo trong phòng).
 *
 * Thuật toán:
 *   - termios: 9600 8N1, chế độ thô; đọc theo dòng (kết thúc bằng \n).
 *   - Checksum: XOR mọi ký tự giữa '$' và '*', so với 2 chữ số hex sau '*'.
 *   - Chấp nhận mọi "talker": $GP (NEO-6M, chỉ GPS), $GN (M8N, nhiều hệ), $GL, $GA, $BD.
 *   - RMC: trạng thái A/V, vĩ độ, kinh độ, tốc độ (knot -> km/h: x 1.852).
 *   - GGA: số vệ tinh.
 *   - Tọa độ NMEA ddmm.mmmm (vĩ độ) / dddmm.mmmm (kinh độ) -> độ thập phân = dd + mm.mmmm/60; S/W -> âm.
 * Luồng GPS: mỗi câu RMC (1 Hz) -> 1 bản ghi telemetry; mất GPS vẫn ghi "chưa có vị trí" mỗi giây.
 */
#ifndef GPS_H
#define GPS_H

#include <pthread.h>

#include "config.h"
#include "telemetry.h"

typedef struct {
    int valid;          /* RMC trạng thái A */
    double lat, lon;    /* độ thập phân */
    double speed_kmh;
    int sats;           /* số vệ tinh (GGA) */
} gps_fix_t;

typedef struct {
    const config_t *cfg;
    telemetry_t *tel;
    pthread_t th;
    volatile int stop, ok;
    gps_fix_t fix;
} gps_task_t;

int gps_task_start(gps_task_t *t, const config_t *cfg, telemetry_t *tel);
void gps_task_stop(gps_task_t *t);

#endif
