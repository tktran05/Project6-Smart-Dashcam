/* gps.c – xem gps.h */
#include "gps.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include "timeutil.h"

static int nmea_checksum_ok(const char *line)
{
    if (line[0] != '$') return 0;
    const char *star = strchr(line, '*');
    if (!star || !star[1] || !star[2]) return 0;
    unsigned x = 0;
    for (const char *p = line + 1; p < star; p++) x ^= (unsigned char)*p;
    char hex[3] = {star[1], star[2], 0};
    return strtoul(hex, NULL, 16) == x;
}

static double nmea_to_deg(const char *f, char hemi)
{
    double v = atof(f);
    double deg = floor(v / 100.0);
    double d = deg + (v - deg * 100.0) / 60.0;
    return (hemi == 'S' || hemi == 'W') ? -d : d;
}

/* tách câu theo dấu phẩy (giữ trường rỗng); trả số trường */
static int split(char *s, char **f, int max)
{
    int n = 0;
    f[n++] = s;
    for (char *p = s; *p && n < max; p++)
        if (*p == ',') { *p = 0; f[n++] = p + 1; }
    return n;
}

/* cập nhật *fx theo một câu; trả 1 nếu là RMC (mỗi giây 1 lần), 0 nếu câu khác hoặc câu hỏng */
static int nmea_parse(const char *line, gps_fix_t *fx)
{
    if (!nmea_checksum_ok(line)) return 0;
    char s[128];
    if (strlen(line) >= sizeof s) return 0; /* câu NMEA chuẩn tối đa 82 ký tự */
    strcpy(s, line);
    *strchr(s, '*') = 0;
    char *f[24];
    int n = split(s, f, 24);
    if (strlen(f[0]) < 6) return 0;
    const char *type = f[0] + 3; /* bỏ "$GP" / "$GN" ... */
    if (!strcmp(type, "RMC") && n >= 10) {
        fx->valid = f[2][0] == 'A' && *f[3] && *f[5]; /* có định vị và có đủ tọa độ */
        if (fx->valid) {
            fx->lat = nmea_to_deg(f[3], f[4][0]);
            fx->lon = nmea_to_deg(f[5], f[6][0]);
            fx->speed_kmh = atof(f[7]) * 1.852;
        } else {
            fx->speed_kmh = 0;
        }
        return 1;
    }
    if (!strcmp(type, "GGA") && n >= 10) fx->sats = atoi(f[7]);
    return 0;
}

/* nguồn dữ liệu: UART thật hoặc file phát lại */
typedef struct {
    char buf[512];     /* byte đã đọc từ UART nhưng chưa đủ dòng */
    size_t len;
    int fd;            /* UART */
    FILE *replay;      /* file NMEA phát lại (NULL nếu dùng UART) */
    FILE *log;         /* ghi lại NMEA thô (NULL = không ghi) */
    double next_rmc_t; /* phát lại: nhịp 1 câu RMC mỗi giây */
} gps_t;

static speed_t baud_const(int b)
{
    switch (b) {
    case 4800: return B4800;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
    default: return B9600;
    }
}

static int gps_open(gps_t *g, const char *device, int baud, const char *replay_path, const char *log_path)
{
    memset(g, 0, sizeof(*g));
    g->fd = -1;
    if (*replay_path) {
        g->replay = fopen(replay_path, "r");
        if (!g->replay) { perror(replay_path); return -1; }
    } else {
        g->fd = open(device, O_RDONLY | O_NOCTTY | O_CLOEXEC);
        if (g->fd < 0) { perror(device); return -1; }
        struct termios t;
        tcgetattr(g->fd, &t);
        cfmakeraw(&t);
        cfsetispeed(&t, baud_const(baud));
        cfsetospeed(&t, baud_const(baud));
        t.c_cflag |= CLOCAL | CREAD;
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        tcsetattr(g->fd, TCSANOW, &t);
        tcflush(g->fd, TCIFLUSH);
    }
    if (*log_path) g->log = fopen(log_path, "a");
    return 0;
}

/* phát lại: trả từng dòng; mỗi khi gặp câu RMC thì chờ đủ 1 s (giống GPS thật) */
static int replay_line(gps_t *g, char *line, size_t n)
{
    if (!fgets(line, (int)n, g->replay)) {
        rewind(g->replay); /* hết file: phát lại từ đầu (demo chạy mãi) */
        if (!fgets(line, (int)n, g->replay)) return -1;
    }
    line[strcspn(line, "\r\n")] = 0;
    if (strlen(line) > 6 && !strncmp(line + 3, "RMC", 3)) {
        double now = mono_now();
        if (g->next_rmc_t == 0) g->next_rmc_t = now;
        if (g->next_rmc_t > now) mono_sleep_until(g->next_rmc_t);
        g->next_rmc_t += 1.0;
    }
    return (int)strlen(line);
}

/* đọc tới 1 dòng (chờ tối đa timeout_s); trả độ dài dòng, 0 nếu hết giờ, -1 nếu lỗi/hết file */
static int gps_read_line(gps_t *g, char *line, size_t n, double timeout_s)
{
    if (g->replay) return replay_line(g, line, n);
    double end = mono_now() + timeout_s;
    for (;;) {
        char *nl = memchr(g->buf, '\n', g->len);
        if (nl) {
            size_t k = (size_t)(nl - g->buf);
            size_t c = k < n - 1 ? k : n - 1;
            memcpy(line, g->buf, c);
            line[c] = 0;
            if (c && line[c - 1] == '\r') line[--c] = 0;
            memmove(g->buf, nl + 1, g->len - k - 1);
            g->len -= k + 1;
            if (g->log && c) { fprintf(g->log, "%s\n", line); fflush(g->log); }
            return (int)c;
        }
        if (g->len >= sizeof g->buf - 1) g->len = 0; /* rác không có \n: bỏ */
        double left = end - mono_now();
        if (left <= 0) return 0;
        struct pollfd p = {g->fd, POLLIN, 0};
        int r = poll(&p, 1, (int)(left * 1000) + 1);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return 0;
        ssize_t m = read(g->fd, g->buf + g->len, sizeof g->buf - 1 - g->len);
        if (m < 0 && errno == EINTR) continue;
        if (m <= 0) return -1;
        g->len += (size_t)m;
    }
}

static void gps_close(gps_t *g)
{
    if (g->fd >= 0) close(g->fd);
    if (g->replay) fclose(g->replay);
    if (g->log) fclose(g->log);
}

/* ---------------- luồng GPS ---------------- */

static void *run(void *arg)
{
    gps_task_t *t = arg;
    const config_t *c = t->cfg;
    gps_t g;
    char log_path[400] = "";
    if (c->gps_log && !c->gps_replay[0]) { /* ghi NMEA thô -> dùng làm file phát lại khi demo */
        char dir[300], ts[32];
        snprintf(dir, sizeof dir, "%s/gps", c->data_dir);
        mkdir(dir, 0755);
        real_time_str(ts, sizeof ts, "%Y%m%d_%H%M%S");
        snprintf(log_path, sizeof log_path, "%s/nmea_%s.nmea", dir, ts);
    }
    t->ok = gps_open(&g, c->gps_device, c->gps_baud, c->gps_replay, log_path) == 0;
    if (t->ok) printf("[gps] %s %s\n", c->gps_replay[0] ? "phát lại" : "đọc", c->gps_replay[0] ? c->gps_replay : c->gps_device);
    else fprintf(stderr, "[gps] không mở được GPS – chữ trên clip chỉ có giờ\n");
    double last_rec = mono_now(), last_rmc = last_rec;
    char line[256];
    while (!t->stop) {
        int n = t->ok ? gps_read_line(&g, line, sizeof line, 0.5) : 0;
        if (n < 0) { gps_close(&g); t->ok = 0; }
        if (!t->ok) sleep_ms(500);
        double now = mono_now();
        int rmc = n > 0 && nmea_parse(line, &t->fix) == 1;
        if (rmc) last_rmc = now;
        else if (now - last_rmc > 3) { /* GPS ngừng gửi (tuột dây): không hiện mãi vị trí cũ */
            t->fix.valid = t->fix.sats = 0;
            t->fix.speed_kmh = 0;
        }
        if (rmc || now - last_rec >= 1.5) {
            telem_t r = {now, time(NULL), rmc && t->fix.valid, t->fix.lat, t->fix.lon,
                         rmc ? t->fix.speed_kmh : 0};
            telemetry_add(t->tel, &r);
            last_rec = now;
        }
    }
    if (t->ok) gps_close(&g);
    return NULL;
}

int gps_task_start(gps_task_t *t, const config_t *cfg, telemetry_t *tel)
{
    memset(t, 0, sizeof(*t));
    t->cfg = cfg;
    t->tel = tel;
    return pthread_create(&t->th, NULL, run, t);
}

void gps_task_stop(gps_task_t *t)
{
    t->stop = 1;
    pthread_join(t->th, NULL);
}
