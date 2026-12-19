/* recorder.c – xem recorder.h */
#include "recorder.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "proc.h"
#include "timeutil.h"

static void on_frame(void *user, const uint8_t *data, size_t len, int keyframe)
{
    recorder_t *r = user;
    double t = mono_now();
    ringbuf_push(r->rb, data, len, t, keyframe);
    r->frames++;
    if (keyframe) r->keyframes++;
    r->last_frame_t = t;
}

static int write_all(int fd, const uint8_t *p, size_t n)
{
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static pid_t start_ffmpeg(recorder_t *r, int *in_fd)
{
    const config_t *c = r->cfg;
    char fr[16], seg[16], pattern[400];
    snprintf(fr, sizeof fr, "%d", c->fps);
    snprintf(seg, sizeof seg, "%d", c->segment_s);
    snprintf(pattern, sizeof pattern, "%s/seg_%%Y%%m%%d_%%H%%M%%S.ts", r->loop_dir);
    char *argv[] = {"ffmpeg", "-hide_banner", "-loglevel", "error", "-fflags", "+genpts",
                    "-framerate", fr, "-f", "h264", "-i", "-",
                    "-c", "copy", "-f", "segment", "-segment_time", seg, "-segment_format", "mpegts",
                    "-reset_timestamps", "1", "-strftime", "1", pattern, NULL};
    return proc_spawn(argv, -1, in_fd, NULL, r->log_path);
}

/* camera: ảnh thô YUV420 width x height @ fps ra stdout */
static pid_t start_camera(recorder_t *r, int *out_fd)
{
    const config_t *c = r->cfg;
    char w[16], h[16], fr[16], rot[8];
    snprintf(w, sizeof w, "%d", c->width);
    snprintf(h, sizeof h, "%d", c->height);
    snprintf(fr, sizeof fr, "%d", c->fps);
    snprintf(rot, sizeof rot, "%d", c->rotation);
    char *argv[] = {"rpicam-vid", "-t", "0", "-n", "--codec", "yuv420", "--width", w, "--height", h,
                    "--framerate", fr, "--mode", (char *)c->camera_mode, "--rotation", rot, "--flush", "-o", "-", NULL};
    return proc_spawn(argv, -1, NULL, out_fd, r->log_path);
}

/* OSD: ảnh thô (stdin = in_fd) -> vẽ chữ -> H.264 phần cứng, SPS/PPS trước mỗi keyframe (stdout) */
static pid_t start_osd(recorder_t *r, int in_fd, int *out_fd)
{
    const config_t *c = r->cfg;
    char size[24], fr[16], br[16], vf[700];
    snprintf(size, sizeof size, "%dx%d", c->width, c->height);
    snprintf(fr, sizeof fr, "%d", c->fps);
    snprintf(br, sizeof br, "%d", c->bitrate);
    int fs = c->height / 24;
    snprintf(vf, sizeof vf,
             "drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf:textfile=%s/osd.txt:"
             "reload=%d:fontsize=%d:fontcolor=white:box=1:boxcolor=black@0.5:boxborderw=%d:x=%d:y=h-th-%d",
             c->data_dir, c->fps / 2, fs, fs / 4, fs / 2, fs);
    char *argv[] = {"ffmpeg", "-hide_banner", "-loglevel", "error",
                    "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", size, "-framerate", fr, "-i", "-",
                    "-vf", vf, "-c:v", "h264_v4l2m2m", "-b:v", br, "-g", fr,
                    "-bsf:v", "dump_extra=freq=keyframe", "-f", "h264", "-", NULL};
    return proc_spawn(argv, in_fd, NULL, out_fd, r->log_path);
}

/* chờ dữ liệu từ fd; trả 0 nếu quá 10 s không có gì (camera treo), hoặc quá 2 s khi đang dừng */
static int wait_data(recorder_t *r, int fd)
{
    struct pollfd p = {fd, POLLIN, 0};
    for (int i = 0; i < (r->stop ? 10 : 50); i++) /* mỗi lượt 200 ms */
        if (poll(&p, 1, 200) > 0) return 1;
    return 0;
}

static void *run(void *arg)
{
    recorder_t *r = arg;
    static uint8_t buf[1 << 16];
    while (!r->stop) {
        int ff_in = -1, cam_out = -1, raw_out = -1;
        r->ff_pid = start_ffmpeg(r, &ff_in);              /* H.264 -> segment */
        r->cam_pid = start_camera(r, &raw_out);           /* camera -> ảnh thô */
        r->osd_pid = r->cam_pid > 0 ? start_osd(r, raw_out, &cam_out) : -1; /* ảnh thô -> chữ -> H.264 */
        if (raw_out >= 0) close(raw_out);                 /* chỉ ffmpeg OSD giữ đầu đọc ảnh thô */
        if (r->ff_pid < 0 || r->cam_pid < 0 || r->osd_pid < 0) {
            fprintf(stderr, "[recorder] không khởi động được tiến trình con\n");
        } else {
            printf("[recorder] đang ghi (camera %d, osd %d, segment %d)\n", r->cam_pid, r->osd_pid, r->ff_pid);
            int hung = 0; /* camera treo */
            h264_init(&r->parser, on_frame, r);
            if (r->stop) kill(r->cam_pid, SIGINT); /* lệnh dừng đến đúng lúc đang khởi động camera */
            for (;;) {
                if (!wait_data(r, cam_out)) {
                    fprintf(stderr, "[recorder] camera không gửi dữ liệu\n");
                    hung = 1;
                    break;
                }
                ssize_t n = read(cam_out, buf, sizeof buf); /* H.264 đã có chữ từ ffmpeg OSD */
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break; /* camera / OSD dừng hoặc chết */
                if (write_all(ff_in, buf, (size_t)n)) { fprintf(stderr, "[recorder] ffmpeg chết\n"); break; }
                h264_feed(&r->parser, buf, (size_t)n);
            }
            if (!hung) h264_flush(&r->parser); /* treo: khung dở đã cũ, mốc thời gian sẽ sai -> bỏ */
            h264_free(&r->parser);
        }
        if (cam_out >= 0) close(cam_out);
        proc_stop(r->cam_pid, SIGINT, 2.0);
        proc_stop(r->osd_pid, SIGTERM, 2.0);
        if (ff_in >= 0) close(ff_in); /* ffmpeg ghi nốt segment cuối rồi thoát */
        proc_stop(r->ff_pid, 0, 5.0);
        r->cam_pid = r->osd_pid = r->ff_pid = 0;
        if (!r->stop) {
            r->restarts++;
            fprintf(stderr, "[recorder] tiến trình con dừng – khởi động lại sau 1 s (lần %lu)\n", r->restarts);
            sleep_ms(1000);
        }
    }
    return NULL;
}

int recorder_start(recorder_t *r, const config_t *cfg, ringbuf_t *rb, const char *loop_dir)
{
    memset(r, 0, sizeof(*r));
    r->cfg = cfg;
    r->rb = rb;
    snprintf(r->loop_dir, sizeof r->loop_dir, "%s", loop_dir);
    snprintf(r->log_path, sizeof r->log_path, "%s/recorder.log", cfg->data_dir);
    return pthread_create(&r->th, NULL, run, r);
}

void recorder_stop(recorder_t *r)
{
    r->stop = 1;
    if (r->cam_pid > 0) kill(r->cam_pid, SIGINT); /* làm read() trả 0 -> luồng thoát vòng */
    pthread_join(r->th, NULL);
}
