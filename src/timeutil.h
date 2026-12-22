/* timeutil.h – thời gian: monotonic cho đồng bộ nội bộ, giờ thực (RTC/Internet) cho tên file và chữ trên video
 *
 * Các hàm nhỏ dùng chung cho nhiều file: lấy giờ, ngủ, đọc nhiệt độ, đo % CPU. Code ở timeutil.c.
 *
 * HAI LOẠI ĐỒNG HỒ – điều quan trọng nhất của file này:
 *
 *   1. Giờ MONO (CLOCK_MONOTONIC): số giây tính từ lúc Pi khởi động, vd 1234.567.
 *      - Chỉ tăng đều, KHÔNG BAO GIỜ nhảy, kể cả khi giờ hệ thống bị chỉnh.
 *      - Không cho biết ngày giờ thật, chỉ dùng để đo khoảng thời gian và so trước / sau.
 *      - Dùng cho: mốc thời gian của khung hình video, mẫu IMU, bản ghi GPS (để khớp chúng với nhau),
 *        chờ có hạn, giữ nhịp 100 Hz, "quá 3 s không có RMC"...
 *      -> mono_now, mono_timespec, mono_sleep_until, cond_init_mono
 *
 *   2. Giờ THỰC (CLOCK_REALTIME): ngày giờ thật, vd 2026-12-21 14:30:05.
 *      - Lấy từ chip RTC DS3231 lúc khởi động, rồi Internet (NTP) chỉnh lại nếu có mạng.
 *      - CÓ THỂ NHẢY: Pi bật lên chưa có giờ đúng, sau đó được chỉnh -> giờ nhảy cả phút hay cả năm.
 *        Nếu đo khoảng thời gian bằng giờ thực, đúng lúc nhảy sẽ ra số sai (âm hoặc rất lớn).
 *      - Chỉ dùng để HIỂN THỊ và ĐẶT TÊN: chữ trên video, tên file, events.log, file GPX.
 *      -> real_time_str, real_time_ms_str, clock_synced
 *
 * AI DÙNG FILE NÀY? (gần như mọi file)
 *   mono_now         : eventclip.c, gps.c, imu.c, main.c, recorder.c, ringbuf.c
 *   mono_timespec    : eventclip.c, ringbuf.c (đổi mốc mono thành dạng hàm chờ cần)
 *   mono_sleep_until : imu.c (nhịp 100 Hz)
 *   sleep_ms         : gps.c, imu.c, main.c, proc.c, recorder.c, storage.c
 *   cond_init_mono   : eventclip.c, ringbuf.c
 *   real_time_str    : main.c (chữ trên video), gps.c (tên file nhật ký NMEA)
 *   real_time_ms_str : main.c (giờ trên trang web), eventclip.c (events.log)
 *   clock_synced, soc_temperature, cpu_percent : main.c, cho trang web
 */
// include guard: xem giải thích ở gps.h
#ifndef TIMEUTIL_H
#define TIMEUTIL_H

#include <pthread.h> // kiểu pthread_cond_t (biến điều kiện) cho cond_init_mono
#include <stddef.h>  // kiểu size_t (số nguyên không âm dùng cho kích thước) cho tham số n
#include <time.h>    // struct timespec (giây + nano giây) cho mono_timespec

// Chỉ có nguyên mẫu (prototype) các hàm. Input / output chi tiết xem comment trong timeutil.c

double mono_now(void);                                   /* CLOCK_MONOTONIC, giây */ // (void) = hàm không nhận tham số
struct timespec mono_timespec(double t);                 /* mốc mono_now() -> timespec (cho các hàm chờ có hạn) */
void mono_sleep_until(double t);                         /* ngủ tới mốc tuyệt đối t */ // t tính bằng giờ mono
void sleep_ms(int ms);                                   // ngủ ms mili giây (1000 ms = 1 s)
void cond_init_mono(pthread_cond_t *cond);               /* biến điều kiện dùng đồng hồ monotonic */
void real_time_str(char *buf, size_t n, const char *fmt); /* giờ địa phương, định dạng strftime */ // vd fmt "%H:%M:%S" -> "14:30:05"
void real_time_ms_str(char *buf, size_t n);              /* "YYYY-mm-dd HH:MM:SS.mmm" */
int clock_synced(void);                                  /* 1 nếu hệ thống đã đồng bộ NTP */
int soc_temperature(double *celsius);                    /* nhiệt độ chip xử lý của Pi */ // trả 0 = đọc được, -1 = không
double cpu_percent(void);                                /* % CPU cả 4 nhân từ lần gọi trước; chỉ gọi từ 1 luồng */

#endif // hết include guard
