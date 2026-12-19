/* storage.c – xem storage.h */
#include "storage.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "timeutil.h"

#define KEEP_DEMO 10 /* chế độ demo: số segment giữ lại */

static int by_name(const void *a, const void *b)
{
    return strcmp(((const file_entry_t *)a)->name, ((const file_entry_t *)b)->name);
}

int list_files(const char *dir, const char *prefix, const char *suffix, file_entry_t **out)
{
    *out = NULL;
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t len = strlen(e->d_name), slen = strlen(suffix);
        if (strncmp(e->d_name, prefix, strlen(prefix)) || len < slen || strcmp(e->d_name + len - slen, suffix)) continue;
        char path[600];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) || !S_ISREG(st.st_mode)) continue;
        if (n == cap) { /* mảng đầy: tăng gấp đôi */
            cap = cap ? 2 * cap : 64;
            file_entry_t *bigger = realloc(*out, sizeof(file_entry_t) * (size_t)cap);
            if (!bigger) break;
            *out = bigger;
        }
        file_entry_t *f = &(*out)[n++];
        snprintf(f->name, sizeof f->name, "%s", e->d_name);
        f->size = (uint64_t)st.st_size;
        f->mtime = st.st_mtime;
    }
    closedir(d);
    if (n > 1) qsort(*out, (size_t)n, sizeof(file_entry_t), by_name);
    return n;
}

static double free_percent(storage_t *s)
{
    struct statvfs v;
    if (statvfs(s->loop_dir, &v)) return 100.0;
    return 100.0 * (double)v.f_bavail / (double)v.f_blocks;
}

static void delete_segment(storage_t *s, const char *name)
{
    char path[600];
    snprintf(path, sizeof path, "%s/%s", s->loop_dir, name);
    if (unlink(path) == 0) printf("[storage] xóa %s\n", path);
}

/* một lượt dọn loop/ */
static void enforce(storage_t *s)
{
    file_entry_t *seg;
    int n = list_files(s->loop_dir, "seg_", "", &seg);
    int full = free_percent(s) < s->min_free_percent;
    for (int i = 0, left = n; i < n - 1; i++) {
        int too_many = s->demo_mode && left > KEEP_DEMO;
        int low = full && free_percent(s) < s->min_free_percent + 5;
        if (!too_many && !low) break;
        /* file đang ghi có thể không đứng cuối (đồng hồ vừa bị chỉnh lùi) -> nhận ra nhờ vừa được sửa */
        if (labs((long)(time(NULL) - seg[i].mtime)) < 10) continue;
        delete_segment(s, seg[i].name);
        left--;
    }
    free(seg);
}

/* tổng dung lượng các file prefix* trong dir; *n = số file */
static uint64_t total_size(const char *dir, const char *prefix, int *n)
{
    file_entry_t *f;
    uint64_t sum = 0;
    *n = list_files(dir, prefix, "", &f);
    for (int i = 0; i < *n; i++) sum += f[i].size;
    free(f);
    return sum;
}

void storage_info(storage_t *s, double *free_pct, uint64_t *loop_bytes, uint64_t *events_bytes, int *n_segments)
{
    int n_events;
    *free_pct = free_percent(s);
    *loop_bytes = total_size(s->loop_dir, "seg_", n_segments);
    *events_bytes = total_size(s->events_dir, "evt_", &n_events);
}

static void *run(void *arg)
{
    storage_t *s = arg;
    for (int tick = 0; !s->stop; tick++) {
        if (tick % 50 == 0) enforce(s); /* 50 x 100 ms = 5 s */
        sleep_ms(100);
    }
    return NULL;
}

int storage_start(storage_t *s, const char *loop_dir, const char *events_dir, int min_free_percent, int demo_mode)
{
    memset(s, 0, sizeof(*s));
    snprintf(s->loop_dir, sizeof s->loop_dir, "%s", loop_dir);
    snprintf(s->events_dir, sizeof s->events_dir, "%s", events_dir);
    s->min_free_percent = min_free_percent;
    s->demo_mode = demo_mode;
    return pthread_create(&s->th, NULL, run, s);
}

void storage_stop(storage_t *s)
{
    s->stop = 1;
    pthread_join(s->th, NULL);
}
