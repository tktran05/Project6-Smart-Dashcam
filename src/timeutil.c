/* timeutil.c */
#include "timeutil.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timex.h>

double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

struct timespec mono_timespec(double t)
{
    struct timespec ts;
    ts.tv_sec = (time_t)t;
    ts.tv_nsec = (long)((t - (double)ts.tv_sec) * 1e9);
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; } /* do làm tròn */
    return ts;
}

void mono_sleep_until(double t)
{
    struct timespec ts = mono_timespec(t);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) != 0) { /* EINTR: ngủ tiếp */ }
}

void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

void cond_init_mono(pthread_cond_t *cond)
{
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(cond, &a);
    pthread_condattr_destroy(&a);
}

void real_time_str(char *buf, size_t n, const char *fmt)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(buf, n, fmt, &tm);
}

void real_time_ms_str(char *buf, size_t n)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    char tmp[32];
    strftime(tmp, sizeof tmp, "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(buf, n, "%s.%03ld", tmp, ts.tv_nsec / 1000000L);
}

int clock_synced(void)
{
    struct timex tx = {0};
    return adjtimex(&tx) != TIME_ERROR && !(tx.status & STA_UNSYNC);
}

static int read_line(const char *path, char *buf, size_t n)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, (int)n, f)) { fclose(f); return -1; }
    fclose(f);
    buf[strcspn(buf, "\n")] = 0;
    return 0;
}

/* driver rtc-ds1307 tạo hwmon "ds3231" (temp1_input, đơn vị m°C) */
int rtc_temperature(double *celsius)
{
    DIR *dir = opendir("/sys/class/hwmon");
    if (!dir) return -1;
    struct dirent *e;
    int rc = -1;
    while ((e = readdir(dir))) {
        if (e->d_name[0] == '.') continue;
        char p[300], name[64], val[32];
        snprintf(p, sizeof p, "/sys/class/hwmon/%s/name", e->d_name);
        if (read_line(p, name, sizeof name) || strcmp(name, "ds3231")) continue;
        snprintf(p, sizeof p, "/sys/class/hwmon/%s/temp1_input", e->d_name);
        if (!read_line(p, val, sizeof val)) { *celsius = atoi(val) / 1000.0; rc = 0; }
        break;
    }
    closedir(dir);
    return rc;
}

int soc_temperature(double *celsius)
{
    char val[32];
    if (read_line("/sys/class/thermal/thermal_zone0/temp", val, sizeof val)) return -1;
    *celsius = atoi(val) / 1000.0;
    return 0;
}

/* /proc/stat: "cpu user nice system idle iowait irq softirq steal" (cộng dồn từ lúc bật máy, gộp mọi nhân) */
double cpu_percent(void)
{
    static unsigned long long last_total, last_idle;
    char line[256];
    unsigned long long v[8] = {0}, total = 0;
    if (read_line("/proc/stat", line, sizeof line)) return 0;
    if (sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
               &v[6], &v[7]) < 5) return 0;
    for (int i = 0; i < 8; i++) total += v[i];
    unsigned long long idle = v[3] + v[4], dt = total - last_total, di = idle - last_idle;
    last_total = total;
    last_idle = idle;
    return dt > 0 && di <= dt ? 100.0 * (double)(dt - di) / (double)dt : 0;
}
