/* config.c – đọc config/dashcam.ini */
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ini.h"

void config_defaults(config_t *c)
{
    memset(c, 0, sizeof(*c));
    c->imu_bus = 1;
    c->imu_addr = 0x68;
    c->imu_range_g = 8;
    c->imu_dlpf = 3;
    detector_default_params(&c->det);
    c->demo_crash_dv_kmh = 5.0;
    c->pre_s = 15;
    c->post_s = 15;
    c->width = 1920;
    c->height = 1080;
    c->fps = 30;
    c->bitrate = 8000000;
    c->segment_s = 60;
    snprintf(c->camera_mode, sizeof c->camera_mode, "%s", "1640:1232");
    snprintf(c->data_dir, sizeof c->data_dir, "%s", "/home/pi/dashcam_data");
    c->min_free_percent = 15;
    snprintf(c->gps_device, sizeof c->gps_device, "%s", "/dev/serial0");
    c->gps_baud = 9600;
    c->gps_log = 1;
    c->web_port = 8000;
    snprintf(c->web_static, sizeof c->web_static, "%s", "web");
    snprintf(c->events_log, sizeof c->events_log, "%s", "/home/pi/dashcam_data/events.log");
}

#define IS(s, n) (strcmp(section, s) == 0 && strcmp(name, n) == 0)

static int handler(void *user, const char *section, const char *name, const char *value)
{
    config_t *c = user;
    double v = strtod(value, NULL);   /* số thực */
    long iv = strtol(value, NULL, 0); /* số nguyên, hiểu cả 0x68 */

    if (IS("imu", "bus")) c->imu_bus = (int)iv;
    else if (IS("imu", "addr")) c->imu_addr = (int)iv;
    else if (IS("imu", "rate_hz")) c->det.rate_hz = v;
    else if (IS("imu", "range_g")) c->imu_range_g = (int)iv;
    else if (IS("imu", "dlpf")) c->imu_dlpf = (int)iv;
    else if (IS("imu", "calib_s")) c->det.calib_s = v;
    else if (IS("detector", "crash_dv_kmh")) c->det.crash_dv_kmh = v;
    else if (IS("detector", "crash_window_ms")) c->det.crash_window_s = v / 1000.0;
    else if (IS("detector", "still_g")) c->det.still_g = v;
    else if (IS("detector", "gravity_tau_s")) c->det.gravity_tau_s = v;
    else if (IS("detector", "demo_crash_dv_kmh")) c->demo_crash_dv_kmh = v;
    else if (IS("detector", "brake_g")) c->det.brake_g = v;
    else if (IS("detector", "brake_min_ms")) c->det.brake_min_s = v / 1000.0;
    else if (IS("detector", "lpf_alpha")) c->det.lpf_alpha = v;
    else if (IS("detector", "cooldown_s")) c->det.cooldown_s = v;
    else if (IS("detector", "long_axis")) {
        int a = detector_axis_from_name(value);
        if (a < 0) { fprintf(stderr, "config: long_axis phải là x, y hoặc z\n"); return 0; }
        c->det.long_axis = a;
    }
    else if (IS("detector", "long_sign")) c->det.long_sign = iv < 0 ? -1 : 1;
    else if (IS("clip", "pre_s")) c->pre_s = v;
    else if (IS("clip", "post_s")) c->post_s = v;
    else if (IS("recording", "width")) c->width = (int)iv;
    else if (IS("recording", "height")) c->height = (int)iv;
    else if (IS("recording", "fps")) c->fps = (int)iv;
    else if (IS("recording", "bitrate")) c->bitrate = (int)iv;
    else if (IS("recording", "segment_s")) c->segment_s = (int)iv;
    else if (IS("recording", "data_dir")) snprintf(c->data_dir, sizeof c->data_dir, "%s", value);
    else if (IS("recording", "demo_mode")) c->demo_mode = (int)iv;
    else if (IS("recording", "rotation")) {
        if (iv != 0 && iv != 180) { fprintf(stderr, "config: rotation phải là 0 hoặc 180\n"); return 0; }
        c->rotation = (int)iv;
    }
    else if (IS("recording", "camera_mode")) snprintf(c->camera_mode, sizeof c->camera_mode, "%s", value);
    else if (IS("storage", "min_free_percent")) c->min_free_percent = (int)iv;
    else if (IS("gps", "device")) snprintf(c->gps_device, sizeof c->gps_device, "%s", value);
    else if (IS("gps", "baud")) c->gps_baud = (int)iv;
    else if (IS("gps", "replay")) snprintf(c->gps_replay, sizeof c->gps_replay, "%s", value);
    else if (IS("gps", "log")) c->gps_log = (int)iv;
    else if (IS("web", "port")) c->web_port = (int)iv;
    else if (IS("web", "static_dir")) snprintf(c->web_static, sizeof c->web_static, "%s", value);
    else if (IS("log", "events_log")) snprintf(c->events_log, sizeof c->events_log, "%s", value);
    else fprintf(stderr, "config: bỏ qua khóa lạ [%s] %s\n", section, name);
    return 1;
}

int config_load(config_t *c, const char *path)
{
    int r = ini_parse(path, handler, c);
    if (c->demo_mode) { /* chế độ demo: đoạn ngắn, ngưỡng va chạm thấp */
        c->segment_s = 10;
        c->det.crash_dv_kmh = c->demo_crash_dv_kmh;
    }
    if (r == -1) fprintf(stderr, "config: không mở được %s\n", path);
    else if (r > 0) fprintf(stderr, "config: lỗi ở dòng %d của %s\n", r, path);
    return r;
}

void config_print(const config_t *c)
{
    const detector_params_t *d = &c->det;
    printf("imu: bus=%d addr=0x%02x rate=%.0f Hz range=±%d g dlpf=%d calib=%.1f s\n",
           c->imu_bus, c->imu_addr, d->rate_hz, c->imu_range_g, c->imu_dlpf, d->calib_s);
    printf("detector: crash ΔV>=%.1f km/h in %.0f ms, brake<%.2f g for >=%.0f ms, alpha=%.2f, cooldown=%.1f s,"
           " gravity tau=%.1f s, axis=%c sign=%+d%s\n",
           d->crash_dv_kmh, d->crash_window_s * 1000, d->brake_g,
           d->brake_min_s * 1000, d->lpf_alpha, d->cooldown_s, d->gravity_tau_s, "xyz"[d->long_axis], d->long_sign,
           c->demo_mode ? "  [DEMO]" : "");
}
