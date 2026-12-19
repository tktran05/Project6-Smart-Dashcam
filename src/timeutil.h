/* timeutil.h – thời gian: monotonic cho đồng bộ nội bộ, giờ thực (RTC/Internet) cho tên file và chữ trên video */
#ifndef TIMEUTIL_H
#define TIMEUTIL_H

#include <pthread.h>
#include <stddef.h>
#include <time.h>

double mono_now(void);                                   /* CLOCK_MONOTONIC, giây */
struct timespec mono_timespec(double t);                 /* mốc mono_now() -> timespec (cho các hàm chờ có hạn) */
void mono_sleep_until(double t);                         /* ngủ tới mốc tuyệt đối t */
void sleep_ms(int ms);
void cond_init_mono(pthread_cond_t *cond);               /* biến điều kiện dùng đồng hồ monotonic */
void real_time_str(char *buf, size_t n, const char *fmt); /* giờ địa phương, định dạng strftime */
void real_time_ms_str(char *buf, size_t n);              /* "YYYY-mm-dd HH:MM:SS.mmm" */
int clock_synced(void);                                  /* 1 nếu hệ thống đã đồng bộ NTP */
int rtc_temperature(double *celsius);                    /* nhiệt độ chip DS3231 */
int soc_temperature(double *celsius);                    /* nhiệt độ chip xử lý của Pi */
double cpu_percent(void);                                /* % CPU cả 4 nhân từ lần gọi trước; chỉ gọi từ 1 luồng */

#endif
