/*
 * dashcam – chương trình chính trên Pi (C11, pthread).
 *
 *   dashcam [-c config/dashcam.ini]
 *
 * Các luồng (mỗi module tự quản luồng của mình):
 *   recorder  : camera -> in chữ (OSD) -> H.264 phần cứng -> segment (loop/) + bộ đệm vòng 18 s trong RAM
 *   imu       : MPU-6050 100 Hz -> detector -> sự kiện -> eventclip
 *   gps       : NMEA (UART hoặc file phát lại) -> telemetry 1 Hz
 *   eventclip : sự kiện -> clip 15 s trước + 15 s sau -> MP4 + GPX + JSON
 *   storage   : xoay vòng loop/ (mỗi 5 s)
 *   web       : clip browser cổng 8000
 *   main      : khởi động, ghi osd.txt mỗi giây, in trạng thái mỗi 5 s, dừng gọn khi Ctrl+C / SIGTERM / mất SSH
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "config.h"
#include "eventclip.h"
#include "gps.h"
#include "imu.h"
#include "recorder.h"
#include "ringbuf.h"
#include "storage.h"
#include "telemetry.h"
#include "timeutil.h"
#include "web.h"

static volatile sig_atomic_t g_stop = 0;
static void on_stop(int s) { (void)s; g_stop = 1; }

/* toàn bộ trạng thái của chương trình */
static struct {
    config_t cfg;
    ringbuf_t rb;
    telemetry_t tel;
    recorder_t rec;
    eventclip_t ec;
    storage_t st;
    imu_task_t imu;
    gps_task_t gps;
    web_t web;
    double fps, cpu; /* cập nhật mỗi 5 s */
} app;

/* osd.txt: dòng chữ in lên mọi khung (ffmpeg drawtext đọc lại file này mỗi nửa giây).
   Ghi file tạm rồi đổi tên -> ffmpeg không bao giờ đọc phải file đang viết dở. */
static void write_osd(const char *path)
{
    char ts[32], line[160], tmp[320];
    real_time_str(ts, sizeof ts, "%Y-%m-%d %H:%M:%S");
    const gps_fix_t *g = &app.gps.fix;
    if (g->valid)
        snprintf(line, sizeof line, "%s | %3.0f km/h | %.5f, %.5f | %d sat", ts, g->speed_kmh, g->lat, g->lon, g->sats);
    else
        snprintf(line, sizeof line, "%s | GPS: no fix", ts);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fputs(line, f);
    fclose(f);
    rename(tmp, path);
}

static const char *json_bool(int b) { return b ? "true" : "false"; }

/* JSON cho /api/status (trang web gọi mỗi 3 s) */
static int status_json(char *buf, size_t n)
{
    const config_t *c = &app.cfg;
    const gps_fix_t *g = &app.gps.fix;
    char now[40];
    int nseg;
    size_t rb_bytes;
    uint64_t loop_b, events_b;
    double span, freep, rtc_temp = -273, soc_temp = -273; /* -273 = không đọc được */
    real_time_ms_str(now, sizeof now);
    ringbuf_stats(&app.rb, &rb_bytes, &span);
    storage_info(&app.st, &freep, &loop_b, &events_b, &nseg);
    rtc_temperature(&rtc_temp);
    soc_temperature(&soc_temp);

    int k = 0; /* số byte đã viết */
    /* ghi hình */
    k += snprintf(buf + k, n - k, "{\"time\":\"%s\",\"recording\":%s,\"fps\":%.1f,\"restarts\":%lu,\"buffer_s\":%.1f,\"buffer_mb\":%.1f,",
                  now, json_bool(mono_now() - app.rec.last_frame_t < 2), app.fps, app.rec.restarts, span, rb_bytes / 1e6);
    /* sự kiện */
    k += snprintf(buf + k, n - k, "\"imu\":%s,\"events\":%u,\"clips\":%u,\"clip_state\":\"%s\",",
                  json_bool(app.imu.ok), app.ec.events, app.ec.clips, eventclip_state_name(app.ec.state));
    /* thẻ nhớ */
    k += snprintf(buf + k, n - k, "\"segments\":%d,\"loop_mb\":%.0f,\"events_mb\":%.0f,\"free_percent\":%.1f,\"rtc_temp_c\":%.1f,\"demo_mode\":%d,",
                  nseg, loop_b / 1e6, events_b / 1e6, freep, rtc_temp, c->demo_mode);
    /* GPS + đồng hồ */
    k += snprintf(buf + k, n - k, "\"gps\":%s,\"gps_fix\":%s,\"gps_sats\":%d,\"lat\":%.6f,\"lon\":%.6f,\"speed_kmh\":%.1f,\"gps_replay\":%s,\"clock_synced\":%s,",
                  json_bool(app.gps.ok), json_bool(g->valid), g->sats, g->lat, g->lon, g->speed_kmh,
                  json_bool(c->gps_replay[0] != 0), json_bool(clock_synced()));
    /* cấu hình + CPU */
    k += snprintf(buf + k, n - k, "\"segment_s\":%d,\"pre_s\":%.0f,\"post_s\":%.0f,\"crash_dv_kmh\":%.1f,\"width\":%d,\"height\":%d,\"cpu_percent\":%.1f,\"cpu_temp_c\":%.1f}",
                  c->segment_s, c->pre_s, c->post_s, c->det.crash_dv_kmh, c->width, c->height, app.cpu, soc_temp);
    return k;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *cfg_path = "config/dashcam.ini";
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "-c") && i + 1 < argc) cfg_path = argv[++i];
    config_t *c = &app.cfg;
    config_defaults(c);
    if (config_load(c, cfg_path)) fprintf(stderr, "(dùng giá trị mặc định)\n");
    config_print(c);

    char loop_dir[300], events_dir[300], osd_path[300];
    snprintf(loop_dir, sizeof loop_dir, "%s/loop", c->data_dir);
    snprintf(events_dir, sizeof events_dir, "%s/events", c->data_dir);
    mkdir(c->data_dir, 0755);
    mkdir(loop_dir, 0755);
    mkdir(events_dir, 0755);
    snprintf(osd_path, sizeof osd_path, "%s/osd.txt", c->data_dir);
    write_osd(osd_path); /* phải có trước khi ffmpeg OSD khởi động */

    struct sigaction sa = {0};
    sa.sa_handler = on_stop;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL); /* mất kết nối SSH: cũng dừng gọn */
    signal(SIGPIPE, SIG_IGN);

    /* bộ đệm = pre_s + 3 s (keyframe cách 1 s + trễ phát hiện), dư 50 % số ô */
    double buf_s = c->pre_s + 3.0;
    ringbuf_init(&app.rb, (int)(buf_s * c->fps * 1.5) + 64, buf_s);
    telemetry_init(&app.tel);

    recorder_start(&app.rec, c, &app.rb, loop_dir);
    eventclip_start(&app.ec, &app.rb, &app.tel, c, events_dir);
    storage_start(&app.st, loop_dir, events_dir, c->min_free_percent, c->demo_mode);
    imu_task_start(&app.imu, c, &app.ec);
    gps_task_start(&app.gps, c, &app.tel);
    web_start(&app.web, c->data_dir, c->web_static, c->web_port, status_json);

    unsigned long last_frames = 0;
    double last_t = mono_now();
    time_t last_osd = 0;
    cpu_percent(); /* lấy mốc đầu */
    while (!g_stop) {
        sleep_ms(200);
        if (time(NULL) != last_osd) { /* mỗi giây mới: cập nhật dòng chữ in lên video */
            last_osd = time(NULL);
            write_osd(osd_path);
        }
        double now = mono_now();
        if (now - last_t >= 5.0) {
            app.fps = (app.rec.frames - last_frames) / (now - last_t);
            last_frames = app.rec.frames;
            last_t = now;
            app.cpu = cpu_percent();
            size_t b;
            double span;
            ringbuf_stats(&app.rb, &b, &span);
            printf("[trạng thái] %.1f khung/s, đệm %.1f s (%.1f MB), sự kiện %u, clip %u (%s), khởi động lại %lu, "
                   "GPS %s %d vệ tinh %.0f km/h\n", app.fps, span, b / 1e6, app.ec.events, app.ec.clips,
                   eventclip_state_name(app.ec.state), app.rec.restarts, app.gps.fix.valid ? "FIX" : "chưa fix",
                   app.gps.fix.sats, app.gps.fix.speed_kmh);
        }
    }

    printf("Đang dừng ...\n");
    imu_task_stop(&app.imu);
    gps_task_stop(&app.gps);
    web_stop(&app.web);
    recorder_stop(&app.rec);
    ringbuf_close(&app.rb);
    eventclip_stop(&app.ec);
    storage_stop(&app.st);
    ringbuf_destroy(&app.rb);
    printf("Đã dừng: %lu khung, %lu keyframe, %u clip\n", app.rec.frames, app.rec.keyframes, app.ec.clips);
    return 0;
}
