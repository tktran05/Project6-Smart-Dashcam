/* telemetry.c – xem telemetry.h */
#include "telemetry.h"

#include <string.h>

void telemetry_init(telemetry_t *t)
{
    memset(t, 0, sizeof(*t));
    pthread_mutex_init(&t->lock, NULL);
}

void telemetry_add(telemetry_t *t, const telem_t *r)
{
    pthread_mutex_lock(&t->lock);
    t->rec[(t->head + t->count) % TELEM_MAX] = *r;
    if (t->count < TELEM_MAX) t->count++;
    else t->head = (t->head + 1) % TELEM_MAX; /* đầy: đè bản ghi cũ nhất */
    pthread_mutex_unlock(&t->lock);
}

int telemetry_range(telemetry_t *t, double t0, double t1, telem_t *out, int max)
{
    int n = 0;
    pthread_mutex_lock(&t->lock);
    for (int i = 0; i < t->count && n < max; i++) {
        const telem_t *r = &t->rec[(t->head + i) % TELEM_MAX];
        if (r->t_mono >= t0 - 1.0 && r->t_mono <= t1) out[n++] = *r;
    }
    pthread_mutex_unlock(&t->lock);
    return n;
}
