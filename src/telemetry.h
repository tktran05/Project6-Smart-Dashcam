/*
 * telemetry.h – nhật ký GPS mỗi giây 1 bản ghi (giờ thực, có định vị không, tọa độ, tốc độ).
 * Giữ 10 phút gần nhất trong RAM (vòng). eventclip lấy các bản ghi trong khoảng thời gian của clip để tạo GPX.
 * Mốc t_mono dùng CLOCK_MONOTONIC – cùng hệ với mốc khung video trong ringbuf, nên khớp nhau.
 */
#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <pthread.h>
#include <time.h>

#define TELEM_MAX 600

typedef struct {
    double t_mono; //mốc thời gian (s) để đồng bộ với bản ghi video và IMU
    time_t real; //giờ thực để ghi vào GPX          
    int gps_valid; //=1 -> fix
    double lat, lon, speed_kmh; //lat = vĩ độ thập phân, bắc là + / lon = kinh độ, đông là + / tốc độ (knot x 1852);
} telem_t; //ghi lại 1 lần đo GPS

typedef struct {
    telem_t rec[TELEM_MAX];
    int head, count;
    pthread_mutex_t lock;
} telemetry_t; //mảng 600 lần đo -> ring buffer

void telemetry_init(telemetry_t *t);
void telemetry_add(telemetry_t *t, const telem_t *r);                                 /* luồng GPS, mỗi giây */
int telemetry_range(telemetry_t *t, double t0, double t1, telem_t *out, int max);    /* bản ghi trong [t0-1, t1] */

#endif
