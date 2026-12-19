/* ringbuf.c – xem ringbuf.h */
#include "ringbuf.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "timeutil.h"

int ringbuf_init(ringbuf_t *rb, int capacity, double max_age_s)
{
    memset(rb, 0, sizeof(*rb));
    rb->slots = calloc((size_t)capacity, sizeof(frame_t *));
    if (!rb->slots) return -1;
    rb->cap = capacity;
    rb->max_age = max_age_s;
    pthread_mutex_init(&rb->lock, NULL);
    cond_init_mono(&rb->cond);
    return 0;
}

static void unref(frame_t *f)
{
    if (--f->refs == 0) {
        free(f->data);
        free(f);
    }
}

static frame_t *at(ringbuf_t *rb, int i) { return rb->slots[(rb->head + i) % rb->cap]; }

static void drop_oldest(ringbuf_t *rb)
{
    frame_t *f = rb->slots[rb->head];
    rb->slots[rb->head] = NULL;
    rb->bytes -= f->size;
    rb->head = (rb->head + 1) % rb->cap;
    rb->count--;
    unref(f);
}

void ringbuf_destroy(ringbuf_t *rb)
{
    pthread_mutex_lock(&rb->lock);
    while (rb->count) drop_oldest(rb);
    pthread_mutex_unlock(&rb->lock);
    free(rb->slots);
    pthread_mutex_destroy(&rb->lock);
    pthread_cond_destroy(&rb->cond);
}

int ringbuf_push(ringbuf_t *rb, const uint8_t *data, size_t size, double t, int keyframe)
{
    frame_t *f = malloc(sizeof(frame_t));
    if (!f) return -1;
    f->data = malloc(size);
    if (!f->data) { free(f); return -1; }
    memcpy(f->data, data, size);
    f->size = size;
    f->t = t;
    f->keyframe = keyframe;
    f->refs = 1;

    pthread_mutex_lock(&rb->lock);
    f->seq = rb->next_seq++;
    while (rb->count > 0 && (rb->count == rb->cap || t - at(rb, 0)->t > rb->max_age)) drop_oldest(rb);
    rb->slots[(rb->head + rb->count) % rb->cap] = f;
    rb->count++;
    rb->bytes += size;
    pthread_cond_broadcast(&rb->cond);
    pthread_mutex_unlock(&rb->lock);
    return 0;
}

int64_t ringbuf_find_keyframe_before(ringbuf_t *rb, double t_target)
{
    int64_t best = -1, oldest_key = -1;
    pthread_mutex_lock(&rb->lock);
    for (int i = 0; i < rb->count; i++) {
        frame_t *f = at(rb, i);
        if (!f->keyframe) continue;
        if (oldest_key < 0) oldest_key = (int64_t)f->seq;
        if (f->t <= t_target) best = (int64_t)f->seq;
        else break;
    }
    pthread_mutex_unlock(&rb->lock);
    return best >= 0 ? best : oldest_key;
}

int ringbuf_get_from(ringbuf_t *rb, uint64_t from_seq, frame_t **out, int max)
{
    int n = 0;
    pthread_mutex_lock(&rb->lock);
    for (int i = 0; i < rb->count && n < max; i++) {
        frame_t *f = at(rb, i);
        if (f->seq < from_seq) continue;
        f->refs++;
        out[n++] = f;
    }
    pthread_mutex_unlock(&rb->lock);
    return n;
}

void ringbuf_release(ringbuf_t *rb, frame_t **frames, int n)
{
    pthread_mutex_lock(&rb->lock);
    for (int i = 0; i < n; i++) unref(frames[i]);
    pthread_mutex_unlock(&rb->lock);
}

int ringbuf_wait(ringbuf_t *rb, uint64_t from_seq, double timeout_s)
{
    struct timespec end = mono_timespec(mono_now() + timeout_s);
    pthread_mutex_lock(&rb->lock);
    while (rb->next_seq <= from_seq && !rb->closed)
        if (pthread_cond_timedwait(&rb->cond, &rb->lock, &end) == ETIMEDOUT) break;
    int ok = rb->next_seq > from_seq;
    pthread_mutex_unlock(&rb->lock);
    return ok;
}

void ringbuf_close(ringbuf_t *rb)
{
    pthread_mutex_lock(&rb->lock);
    rb->closed = 1;
    pthread_cond_broadcast(&rb->cond);
    pthread_mutex_unlock(&rb->lock);
}

void ringbuf_stats(ringbuf_t *rb, size_t *bytes, double *span_s)
{
    pthread_mutex_lock(&rb->lock);
    *bytes = rb->bytes;
    *span_s = rb->count > 1 ? at(rb, rb->count - 1)->t - at(rb, 0)->t : 0;
    pthread_mutex_unlock(&rb->lock);
}
