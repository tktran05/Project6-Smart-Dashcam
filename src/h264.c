/* h264.c – xem thuật toán trong h264.h */
#include "h264.h"

#include <stdlib.h>
#include <string.h>

void h264_init(h264_parser_t *p, h264_frame_cb cb, void *user)
{
    memset(p, 0, sizeof(*p));
    p->cb = cb;
    p->user = user;
}

void h264_free(h264_parser_t *p)
{
    free(p->buf);
    p->buf = NULL;
}

/* phát khung = buf[0 .. end), giữ lại phần sau */
static void emit(h264_parser_t *p, size_t end)
{
    if (p->has_slice) p->cb(p->user, p->buf, end, p->key);
    memmove(p->buf, p->buf + end, p->len - end);
    p->len -= end;
    p->scan -= end;
    p->has_slice = p->key = 0;
}

/* gặp NAL có mã bắt đầu 00 00 01 ở vị trí pos */
static void on_nal_start(h264_parser_t *p, size_t pos)
{
    int type = p->buf[pos + 3] & 0x1F;
    int slice = type == 1 || type == 5;
    int first_mb0 = slice && (p->buf[pos + 4] & 0x80);
    int starts_frame = (type >= 6 && type <= 9) || first_mb0;
    if (p->has_slice && starts_frame) {
        if (p->buf[pos - 1] == 0) pos--; /* mã bắt đầu 4 byte: byte 0 đứng trước thuộc về khung mới */
        emit(p, pos);
    }
    if (slice) p->has_slice = 1;
    if (type == 5) p->key = 1;
}

void h264_feed(h264_parser_t *p, const uint8_t *data, size_t len)
{
    if (p->len + len > p->cap) {
        size_t cap = p->cap ? p->cap : 1 << 20;
        while (p->len + len > cap) cap *= 2;
        uint8_t *nb = realloc(p->buf, cap);
        if (!nb) return; /* hết RAM: bỏ khối này */
        p->buf = nb;
        p->cap = cap;
    }
    memcpy(p->buf + p->len, data, len);
    p->len += len;

    /* cần 2 byte sau mã bắt đầu (header + byte đầu payload) mới quyết định được */
    while (p->scan + 5 <= p->len) {
        const uint8_t *b = p->buf + p->scan;
        if (b[0] == 0 && b[1] == 0 && b[2] == 1) {
            p->scan += 4; /* qua mã bắt đầu + header */
            on_nal_start(p, p->scan - 4);
        } else {
            p->scan++;
        }
    }
}

void h264_flush(h264_parser_t *p)
{
    if (p->len) emit(p, p->len);
}
