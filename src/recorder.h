/*
 * recorder.h – ghi video vòng lặp (gói công việc 1) + cấp khung cho bộ đệm vòng (gói 2).
 *
 *   rpicam-vid (ảnh thô YUV420) ──► ffmpeg OSD: drawtext đọc data_dir/osd.txt ──► h264_v4l2m2m (HW, keyframe/1 s)
 *        ──H.264──► luồng recorder ─┬─► stdin ffmpeg -c copy -f segment -> loop/seg_YYYYmmdd_HHMMSS.ts
 *                                   └─► h264.c tách khung -> ringbuf_push(khung, mốc monotonic, keyframe?)
 * Chữ (giờ · tốc độ · tọa độ) được in lên MỌI khung trước khi nén – giống dashcam thương mại.
 * main.c ghi osd.txt mỗi giây. Một tiến trình con chết, hoặc 10 s không có dữ liệu (camera treo) -> dừng tất cả, chờ 1 s, khởi động lại.
 */
#ifndef RECORDER_H
#define RECORDER_H

#include <pthread.h>
#include <sys/types.h>

#include "config.h"
#include "h264.h"
#include "ringbuf.h"

typedef struct {
    const config_t *cfg;
    ringbuf_t *rb;
    char loop_dir[300], log_path[320];
    pthread_t th;
    volatile int stop;
    pid_t cam_pid, osd_pid, ff_pid;
    h264_parser_t parser;
    volatile unsigned long frames, keyframes, restarts;
    volatile double last_frame_t;
} recorder_t;

int recorder_start(recorder_t *r, const config_t *cfg, ringbuf_t *rb, const char *loop_dir);
void recorder_stop(recorder_t *r);

#endif
