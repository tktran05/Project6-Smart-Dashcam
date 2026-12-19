/*
 * ringbuf.h – bộ đệm vòng giữ N giây khung H.264 gần nhất trong RAM.
 *
 * - Mỗi khung: dữ liệu (cấp phát riêng), số thứ tự seq tăng dần, mốc thời gian monotonic, cờ keyframe,
 *   bộ đếm tham chiếu (ref-count).
 * - push(): thêm khung mới; nếu quá max_age giây hoặc hết chỗ thì bỏ khung cũ nhất.
 *   Khung bị bỏ khỏi vòng nhưng vẫn đang được luồng ghi clip giữ (ref > 0) thì chỉ giải phóng khi thả ra.
 * - get_from(): lấy (và giữ ref) các khung có seq >= from_seq – luồng ghi clip đọc mà KHÔNG khóa lâu,
 *   nên luồng camera không bao giờ bị chặn bởi việc ghi thẻ nhớ.
 * - find_keyframe_before(t): seq của keyframe mới nhất có mốc <= t (không có thì keyframe cũ nhất).
 * - wait(from_seq): chờ có khung seq >= from_seq (dùng cho trạng thái RECORDING_POST).
 */
#ifndef RINGBUF_H
#define RINGBUF_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    size_t size;
    double t;          /* CLOCK_MONOTONIC lúc nhận khung (s) */
    uint64_t seq;
    int keyframe;
    int refs;          /* 1 = do bộ đệm giữ; +1 cho mỗi người đọc */
} frame_t;

typedef struct {
    frame_t **slots;
    int cap, head, count;   /* head = vị trí khung cũ nhất */
    double max_age;
    uint64_t next_seq;
    size_t bytes;
    int closed;
    pthread_mutex_t lock;
    pthread_cond_t cond;
} ringbuf_t;

int ringbuf_init(ringbuf_t *rb, int capacity, double max_age_s);
void ringbuf_destroy(ringbuf_t *rb);
int ringbuf_push(ringbuf_t *rb, const uint8_t *data, size_t size, double t, int keyframe);
/* seq của keyframe mới nhất có t <= t_target; nếu không có keyframe nào <= t thì keyframe cũ nhất; -1 nếu rỗng */
int64_t ringbuf_find_keyframe_before(ringbuf_t *rb, double t_target);
/* điền tối đa max khung có seq >= from_seq vào out[] (đã giữ ref); trả số khung */
int ringbuf_get_from(ringbuf_t *rb, uint64_t from_seq, frame_t **out, int max);
void ringbuf_release(ringbuf_t *rb, frame_t **frames, int n);
/* chờ tới khi có khung seq >= from_seq hoặc hết timeout_s; trả 1 nếu có, 0 nếu hết giờ / đã đóng */
int ringbuf_wait(ringbuf_t *rb, uint64_t from_seq, double timeout_s);
void ringbuf_close(ringbuf_t *rb); /* đánh thức mọi người đang chờ (khi tắt chương trình) */
void ringbuf_stats(ringbuf_t *rb, size_t *bytes, double *span_s); /* dung lượng và số giây đang giữ */

#endif
