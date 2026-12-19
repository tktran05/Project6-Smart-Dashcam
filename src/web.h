/*
 * web.h – Clip browser: máy chủ HTTP nhúng (Mongoose, 1 file C) trong chương trình dashcam.
 *
 *   GET /api/status    -> trạng thái hiện tại (main.c cung cấp qua hàm status_fn)
 *   GET /api/events    -> mảng JSON gộp từ events/evt_*.json (mới nhất trước) + có mp4/gpx không
 *   GET /api/segments  -> danh sách loop/seg_*.ts (tên, MB)
 *   GET /events/<file> -> clip MP4 / GPX / JSON (hỗ trợ Range -> tua video trên điện thoại)
 *   GET /loop/<file>   -> tải segment .ts
 *   GET /play/<seg>.mp4 -> xem segment trên trình duyệt (đổi .ts -> MP4 khi cần, có cache)
 *   GET /              -> thư mục web/ (index.html, app.js, style.css)
 * Chạy trong luồng riêng, vòng mg_mgr_poll().
 */
#ifndef WEB_H
#define WEB_H

#include <limits.h>
#include <pthread.h>
#include <stddef.h>

/* điền JSON trạng thái vào buf, trả độ dài */
typedef int (*web_status_fn)(char *buf, size_t n);

typedef struct {
    char data_dir[256], static_dir[PATH_MAX];
    web_status_fn status_fn;
    int port;
    pthread_t th;
    volatile int stop;
} web_t;

int web_start(web_t *w, const char *data_dir, const char *static_dir, int port, web_status_fn fn);
void web_stop(web_t *w);

#endif
