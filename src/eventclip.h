/*
 * eventclip.h – ghi clip sự kiện từ bộ đệm vòng (máy trạng thái, xem models/uml/09_state_eventclip.puml).
 *
 *   IDLE ──sự kiện t──► DUMPING_PRE: k = keyframe ≤ t − pre_s; ghi NGAY các khung [k .. mới nhất]
 *        ──────────────► RECORDING_POST: ghi tiếp khung mới đến khi mốc khung ≥ t_end (= t + post_s);
 *                         sự kiện mới trong lúc này: t_end = t' + post_s (kéo dài, gộp vào clip)
 *        ──────────────► EXPORTING: evt_*.h264 -> evt_*.mp4 (copy) + evt_*.gpx, ghi evt_*.json sau cùng
 *        ──────────────► IDLE
 * Chạy trong luồng riêng; eventclip_trigger() chỉ ghi log và đưa sự kiện vào hàng đợi (gọi từ luồng IMU).
 */
#ifndef EVENTCLIP_H
#define EVENTCLIP_H

#include <pthread.h>

#include "config.h"
#include "detector.h"
#include "ringbuf.h"
#include "telemetry.h"

typedef enum { EC_IDLE = 0, EC_DUMPING_PRE, EC_RECORDING_POST, EC_EXPORTING } ec_state_t;

typedef struct {
    double t;          /* CLOCK_MONOTONIC lúc phát hiện (s) */
    evt_kind_t kind;   /* crash / brake */
    double peak_g, dv_kmh;
} clip_event_t;

typedef struct {
    ringbuf_t *rb;
    telemetry_t *tel;
    const config_t *cfg;
    char events_dir[300], log_path[320];
    pthread_t th;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    clip_event_t q[32];        /* hàng đợi sự kiện */
    int qn, stop;
    volatile ec_state_t state;
    unsigned events, clips;    /* số sự kiện nhận được (kể cả bị gộp), số clip đã xuất */
} eventclip_t;

int eventclip_start(eventclip_t *ec, ringbuf_t *rb, telemetry_t *tel, const config_t *cfg, const char *events_dir);
void eventclip_trigger(eventclip_t *ec, const clip_event_t *e);
void eventclip_stop(eventclip_t *ec);
const char *eventclip_state_name(ec_state_t s);

#endif
