/* eventclip.c – xem eventclip.h */
#include "eventclip.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "exporter.h"
#include "timeutil.h"

#define BATCH 256

const char *eventclip_state_name(ec_state_t s)
{
    static const char *n[] = {"IDLE", "DUMPING_PRE", "RECORDING_POST", "EXPORTING"};
    return (s >= 0 && s <= 3) ? n[s] : "?";
}

void eventclip_trigger(eventclip_t *ec, const clip_event_t *e)
{
    /* ghi ngay vào events.log (kể cả khi sự kiện sẽ được gộp vào clip đang ghi) */
    const char *kind = event_kind_name(e->kind);
    char rt[40];
    real_time_ms_str(rt, sizeof rt);
    printf(">>> SỰ KIỆN %s  đỉnh %.2f g  ΔV %.1f km/h  (%s)\n", kind, e->peak_g, e->dv_kmh, rt);
    FILE *f = fopen(ec->cfg->events_log, "a");
    if (f) {
        fprintf(f, "%s  %-6s  peak=%.2f  dv=%.2f\n", rt, kind, e->peak_g, e->dv_kmh);
        fclose(f);
    }
    pthread_mutex_lock(&ec->lock);
    ec->events++;
    if (ec->qn < (int)(sizeof ec->q / sizeof ec->q[0])) ec->q[ec->qn++] = *e;
    pthread_cond_signal(&ec->cond);
    pthread_mutex_unlock(&ec->lock);
}

/* lấy sự kiện đầu hàng đợi; chờ tối đa timeout_s. Trả 1 nếu có. */
static int pop(eventclip_t *ec, clip_event_t *e, double timeout_s)
{
    struct timespec end = mono_timespec(mono_now() + timeout_s);
    pthread_mutex_lock(&ec->lock);
    while (ec->qn == 0 && !ec->stop && timeout_s > 0)
        if (pthread_cond_timedwait(&ec->cond, &ec->lock, &end)) break;
    int got = ec->qn > 0;
    if (got) {
        *e = ec->q[0];
        ec->qn--;
        memmove(ec->q, ec->q + 1, sizeof(ec->q[0]) * (size_t)ec->qn);
    }
    pthread_mutex_unlock(&ec->lock);
    return got;
}

typedef struct {
    int frames, merged;     /* số khung đã ghi, số sự kiện gộp thêm */
    double first_t, last_t; /* mốc khung đầu / cuối */
    evt_kind_t kind;        /* có va chạm trong các sự kiện đã gộp thì là crash */
    double peak, dv;        /* đỉnh mạnh nhất trong các sự kiện đã gộp */
} clip_info_t;

/* ghi các khung từ pre_s giây trước sự kiện tới post_s giây sau sự kiện (cuối cùng) vào f */
static clip_info_t write_frames(eventclip_t *ec, const clip_event_t *e, FILE *f)
{
    const double post = ec->cfg->post_s;
    clip_info_t c = {.kind = e->kind, .peak = e->peak_g, .dv = e->dv_kmh};
    double t_end = e->t + post;
    frame_t *fr[BATCH];

    /* DUMPING_PRE: bắt đầu từ keyframe ≤ t − pre (khung thường không tự giải mã được) */
    ec->state = EC_DUMPING_PRE;
    int64_t key = ringbuf_find_keyframe_before(ec->rb, e->t - ec->cfg->pre_s);
    uint64_t next = key >= 0 ? (uint64_t)key : 0;

    for (;;) {
        int n = ringbuf_get_from(ec->rb, next, fr, BATCH), done = 0;
        for (int i = 0; i < n && !done; i++) {
            next = fr[i]->seq + 1;
            if (c.frames == 0) { /* khung đầu tiên phải là keyframe */
                if (!fr[i]->keyframe) continue;
                c.first_t = fr[i]->t;
            }
            fwrite(fr[i]->data, 1, fr[i]->size, f);
            c.last_t = fr[i]->t;
            c.frames++;
            done = c.last_t >= t_end;
        }
        ringbuf_release(ec->rb, fr, n);
        if (done) break;
        if (n == BATCH) continue; /* còn khung đã đệm */

        /* RECORDING_POST: hết khung đã đệm -> chờ khung mới; sự kiện mới thì kéo dài clip */
        if (ec->state == EC_DUMPING_PRE) {
            fflush(f);
            ec->state = EC_RECORDING_POST;
        }
        clip_event_t e2;
        while (pop(ec, &e2, 0)) {
            if (e2.t + post > t_end) t_end = e2.t + post;
            if (e2.kind == EVT_CRASH && c.kind == EVT_BRAKE) { /* phanh rồi va chạm: tính là va chạm */
                c.kind = EVT_CRASH;
                c.peak = e2.peak_g;
            } else if (e2.kind == c.kind && fabs(e2.peak_g) > fabs(c.peak)) { /* đỉnh phanh là số âm */
                c.peak = e2.peak_g;
            }
            if (e2.dv_kmh > c.dv) c.dv = e2.dv_kmh;
            c.merged++;
        }
        if (ec->stop) break;
        if (!ringbuf_wait(ec->rb, next, 2.0) && mono_now() > t_end + 5) break; /* camera ngừng: kết thúc clip */
    }
    return c;
}

static void record_clip(eventclip_t *ec, const clip_event_t *e)
{
    /* giờ thực lúc xảy ra sự kiện (giờ hệ thống lấy từ RTC/Internet) */
    time_t when = time(NULL) - (time_t)(mono_now() - e->t + 0.5);
    struct tm tm;
    localtime_r(&when, &tm);
    char name[64], iso[32], stem[400], h264[420], json[420];
    strftime(iso, sizeof iso, "%Y%m%d_%H%M%S", &tm);
    snprintf(name, sizeof name, "evt_%s_%s", iso, event_kind_name(e->kind));
    strftime(iso, sizeof iso, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(stem, sizeof stem, "%s/%s", ec->events_dir, name);
    snprintf(h264, sizeof h264, "%s.h264", stem);
    snprintf(json, sizeof json, "%s.json", stem);

    FILE *f = fopen(h264, "wb");
    if (!f) { perror(h264); return; }
    clip_info_t c = write_frames(ec, e, f);
    int bad = ferror(f);
    if (fclose(f) || bad) fprintf(stderr, "[eventclip] lỗi ghi %s (thẻ đầy?)\n", h264); /* vẫn thử xuất phần đã ghi */

    /* EXPORTING: MP4 (copy) + GPX; JSON ghi SAU CÙNG -> web chỉ hiện clip khi đã xong */
    ec->state = EC_EXPORTING;
    double pre_s = c.frames ? e->t - c.first_t : 0, post_s = c.frames ? c.last_t - e->t : 0;
    int json_ok = 0, mp4_ok = c.frames > 0 && exporter_to_mp4(stem, ec->cfg->fps, ec->log_path) == 0;
    if (mp4_ok) {
        static telem_t tel[TELEM_MAX];
        exporter_gpx(stem, tel, telemetry_range(ec->tel, c.first_t, c.last_t, tel, TELEM_MAX));
        f = fopen(json, "w");
        if (f) {
            fprintf(f,
                    "{\n  \"name\": \"%s\",\n  \"time\": \"%s\",\n  \"kind\": \"%s\",\n  \"peak_g\": %.2f,\n"
                    "  \"dv_kmh\": %.2f,\n  \"pre_s\": %.2f,\n  \"post_s\": %.2f,\n  \"frames\": %d,\n  \"merged\": %d\n}\n",
                    name, iso, event_kind_name(c.kind), c.peak, c.dv, pre_s, post_s, c.frames, c.merged);
            json_ok = fclose(f) == 0;
        }
        if (json_ok) remove(h264); /* không cần nữa */
        else { perror(json); remove(json); }
    }
    printf("[eventclip] %s: %d khung, trước %.2f s, sau %.2f s, gộp %d, MP4 %s, xong sau %.1f s\n", stem, c.frames,
           pre_s, post_s, c.merged, json_ok ? "OK" : "LỖI", mono_now() - e->t);
    if (!json_ok) return; /* chưa thành clip xem được: giữ lại .h264, không đếm */
    pthread_mutex_lock(&ec->lock);
    ec->clips++;
    pthread_mutex_unlock(&ec->lock);
}

static void *run(void *arg)
{
    eventclip_t *ec = arg;
    while (!ec->stop) {
        clip_event_t e;
        ec->state = EC_IDLE;
        if (pop(ec, &e, 0.5)) record_clip(ec, &e);
    }
    return NULL;
}

int eventclip_start(eventclip_t *ec, ringbuf_t *rb, telemetry_t *tel, const config_t *cfg, const char *events_dir)
{
    memset(ec, 0, sizeof(*ec));
    ec->rb = rb;
    ec->tel = tel;
    ec->cfg = cfg;
    snprintf(ec->events_dir, sizeof ec->events_dir, "%s", events_dir);
    snprintf(ec->log_path, sizeof ec->log_path, "%s/ffmpeg_export.log", events_dir);
    pthread_mutex_init(&ec->lock, NULL);
    cond_init_mono(&ec->cond);
    return pthread_create(&ec->th, NULL, run, ec);
}

void eventclip_stop(eventclip_t *ec)
{
    pthread_mutex_lock(&ec->lock);
    ec->stop = 1;
    pthread_cond_broadcast(&ec->cond);
    pthread_mutex_unlock(&ec->lock);
    pthread_join(ec->th, NULL);
}
