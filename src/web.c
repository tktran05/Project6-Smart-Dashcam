/* web.c – xem web.h */
#include "web.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "mongoose.h"
#include "proc.h"
#include "storage.h"

#define JSON_HEADERS "Content-Type: application/json\r\nCache-Control: no-store\r\n"

/* có file dir/stem+ext không */
static int exists(const char *dir, const char *stem, const char *ext)
{
    char p[600];
    snprintf(p, sizeof p, "%s/%s%s", dir, stem, ext);
    return access(p, R_OK) == 0;
}

static void api_events(struct mg_connection *c, web_t *w)
{
    char dir[300];
    snprintf(dir, sizeof dir, "%s/events", w->data_dir);
    file_entry_t *v;
    int n = list_files(dir, "evt_", ".json", &v);
    size_t cap = 4096 + (size_t)n * 1024, len = 0;
    char *out = malloc(cap);
    if (!out) { mg_http_reply(c, 500, "", "oom\n"); free(v); return; }
    len += (size_t)snprintf(out + len, cap - len, "[");
    for (int i = n - 1; i >= 0; i--) { /* mới nhất trước */
        char path[600], body[900];
        snprintf(path, sizeof path, "%s/%s", dir, v[i].name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        body[fread(body, 1, sizeof body - 1, f)] = 0;
        fclose(f);
        char *end = strrchr(body, '}'); /* chèn thêm trường mp4/gpx trước dấu } cuối */
        if (!end) continue;
        *end = 0;
        char *stem = v[i].name;
        stem[strlen(stem) - 5] = 0; /* bỏ ".json" */
        len += (size_t)snprintf(out + len, cap - len, "%s%s,  \"mp4\": %s,  \"gpx\": %s}", len > 1 ? "," : "", body,
                                exists(dir, stem, ".mp4") ? "true" : "false", exists(dir, stem, ".gpx") ? "true" : "false");
        if (len > cap - 1100) break;
    }
    snprintf(out + len, cap - len, "]");
    mg_http_reply(c, 200, JSON_HEADERS, "%s", out);
    free(out);
    free(v);
}

static void api_segments(struct mg_connection *c, web_t *w)
{
    char dir[300];
    snprintf(dir, sizeof dir, "%s/loop", w->data_dir);
    file_entry_t *v;
    int n = list_files(dir, "seg_", ".ts", &v);
    size_t cap = 256 + (size_t)n * 96, len = 0;
    char *out = malloc(cap);
    if (!out) { mg_http_reply(c, 500, "", "oom\n"); free(v); return; }
    len += (size_t)snprintf(out + len, cap - len, "[");
    for (int i = n - 1; i >= 0; i--) /* mới nhất trước */
        len += (size_t)snprintf(out + len, cap - len, "%s{\"name\":\"%s\",\"mb\":%.1f}", i < n - 1 ? "," : "", v[i].name,
                                v[i].size / 1e6);
    snprintf(out + len, cap - len, "]");
    mg_http_reply(c, 200, JSON_HEADERS, "%s", out);
    free(out);
    free(v);
}

/* tên segment hợp lệ: seg_YYYYmmdd_HHMMSS (chặn mọi đường dẫn lạ) */
static int valid_seg(const char *s, size_t n)
{
    static const char *pat = "seg_dddddddd_dddddd";
    if (n != strlen(pat)) return 0;
    for (size_t i = 0; i < n; i++)
        if (pat[i] == 'd' ? (s[i] < '0' || s[i] > '9') : s[i] != pat[i]) return 0;
    return 1;
}

/* GET /play/seg_xxx.mp4: trình duyệt không phát được .ts -> đổi sang MP4 (copy, ~0.5 s),
   cất trong data_dir/cache (giữ 10 file gần nhất) rồi phát, có hỗ trợ tua (Range) */
static void play_segment(struct mg_connection *c, struct mg_http_message *hm, web_t *w)
{
    struct mg_str u = hm->uri;
    const char *name = u.buf + 6; /* sau "/play/" */
    size_t n = u.len - 6;
    if (n < 5 || memcmp(name + n - 4, ".mp4", 4) || !valid_seg(name, n - 4)) {
        mg_http_reply(c, 400, "", "tên segment không hợp lệ\n");
        return;
    }
    char stem[32], ts[400], cache[300], mp4[400], tmp[400];
    snprintf(stem, sizeof stem, "%.*s", (int)(n - 4), name);
    snprintf(ts, sizeof ts, "%s/loop/%s.ts", w->data_dir, stem);
    snprintf(cache, sizeof cache, "%s/cache", w->data_dir);
    snprintf(mp4, sizeof mp4, "%s/%s.mp4", cache, stem);
    struct stat st;
    if (stat(ts, &st)) { mg_http_reply(c, 404, "", "không có segment này\n"); return; }
    if (labs((long)(time(NULL) - st.st_mtime)) < 3) { /* vừa được ghi thêm: đổi lúc này sẽ ra MP4 thiếu */
        mg_http_reply(c, 409, "", "segment đang được ghi\n");
        return;
    }
    if (access(mp4, R_OK)) {
        mkdir(cache, 0755);
        snprintf(tmp, sizeof tmp, "%s/tmp_%s.mp4", cache, stem);
        char *argv[] = {"ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", ts,
                        "-c", "copy", "-movflags", "+faststart", tmp, NULL};
        if (proc_run(argv, NULL) != 0 || rename(tmp, mp4)) {
            unlink(tmp);
            mg_http_reply(c, 500, "", "không chuyển được sang MP4\n");
            return;
        }
        file_entry_t *v; /* giữ 10 file gần nhất trong cache */
        int k = list_files(cache, "seg_", ".mp4", &v);
        for (int i = 0; i < k - 10; i++) {
            char p[600];
            if (!strncmp(v[i].name, stem, strlen(stem))) continue; /* file sắp phát */
            snprintf(p, sizeof p, "%s/%s", cache, v[i].name);
            unlink(p);
        }
        free(v);
    }
    struct mg_http_serve_opts o = {0};
    mg_http_serve_file(c, hm, mp4, &o);
}

static void handler(struct mg_connection *c, int ev, void *ev_data)
{
    if (ev != MG_EV_HTTP_MSG) return;
    web_t *w = c->fn_data;
    struct mg_http_message *hm = ev_data;
    if (mg_match(hm->uri, mg_str("/api/status"), NULL)) {
        char buf[2048];
        w->status_fn(buf, sizeof buf);
        mg_http_reply(c, 200, JSON_HEADERS, "%s", buf);
    } else if (mg_match(hm->uri, mg_str("/api/events"), NULL)) {
        api_events(c, w);
    } else if (mg_match(hm->uri, mg_str("/api/segments"), NULL)) {
        api_segments(c, w);
    } else if (mg_match(hm->uri, mg_str("/play/*"), NULL)) {
        play_segment(c, hm, w);
    } else if (mg_match(hm->uri, mg_str("/events/*"), NULL) || mg_match(hm->uri, mg_str("/loop/*"), NULL)) {
        /* thư mục dữ liệu: chỉ cho xem 2 thư mục con này; Mongoose tự chặn "../" và hỗ trợ Range */
        struct mg_http_serve_opts o = {.root_dir = w->data_dir, .mime_types = "ts=video/mp2t,gpx=application/gpx+xml"};
        mg_http_serve_dir(c, hm, &o);
    } else {
        struct mg_http_serve_opts o = {.root_dir = w->static_dir};
        mg_http_serve_dir(c, hm, &o);
    }
}

static void *run(void *arg)
{
    web_t *w = arg;
    struct mg_mgr mgr;
    char url[64];
    mg_log_set(MG_LL_ERROR);
    mg_mgr_init(&mgr);
    snprintf(url, sizeof url, "http://0.0.0.0:%d", w->port);
    if (!mg_http_listen(&mgr, url, handler, w)) {
        fprintf(stderr, "[web] không mở được cổng %d\n", w->port);
        mg_mgr_free(&mgr);
        return NULL;
    }
    printf("[web] clip browser: http://<ip-cua-pi>:%d/\n", w->port);
    while (!w->stop) mg_mgr_poll(&mgr, 200);
    mg_mgr_free(&mgr);
    return NULL;
}

int web_start(web_t *w, const char *data_dir, const char *static_dir, int port, web_status_fn fn)
{
    memset(w, 0, sizeof(*w));
    w->status_fn = fn;
    snprintf(w->data_dir, sizeof w->data_dir, "%s", data_dir);
    char full[PATH_MAX]; /* realpath() cần bộ đệm PATH_MAX */
    snprintf(w->static_dir, sizeof w->static_dir, "%s", realpath(static_dir, full) ? full : static_dir);
    w->port = port;
    return pthread_create(&w->th, NULL, run, w);
}

void web_stop(web_t *w)
{
    w->stop = 1;
    pthread_join(w->th, NULL);
}
