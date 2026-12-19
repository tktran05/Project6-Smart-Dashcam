/*
 * h264.h – tách luồng H.264 Annex-B (từ ffmpeg OSD) thành từng KHUNG (access unit).
 *
 * Thuật toán:
 *   - Dò mã bắt đầu 00 00 01 (hoặc 00 00 00 01); giữa 2 mã bắt đầu là 1 NAL.
 *   - nal_type = byte đầu & 0x1F:  1 = lát cắt thường, 5 = IDR (keyframe), 6 = SEI, 7 = SPS, 8 = PPS, 9 = AUD.
 *   - Một khung MỚI bắt đầu khi (đã có lát cắt trong khung hiện tại) và gặp:
 *       NAL 6/7/8/9, hoặc lát cắt (1/5) có first_mb_in_slice = 0 (bit đầu của payload = 1).
 *   - Khung gồm nguyên các byte (kể cả mã bắt đầu), keyframe nếu chứa NAL 5.
 * Chỉ cần gọi h264_feed() với từng khối byte đọc được; mỗi khi đủ 1 khung thì gọi callback.
 */
#ifndef H264_H
#define H264_H

#include <stddef.h>
#include <stdint.h>

typedef void (*h264_frame_cb)(void *user, const uint8_t *data, size_t len, int keyframe);

typedef struct {
    uint8_t *buf;        /* byte chưa xử lý xong (khung đang gom) */
    size_t len, cap;
    size_t scan;         /* vị trí đã quét tới */
    int has_slice, key;  /* khung đang gom: đã có lát cắt chưa, có phải keyframe không */
    h264_frame_cb cb;
    void *user;
} h264_parser_t;

void h264_init(h264_parser_t *p, h264_frame_cb cb, void *user);
void h264_feed(h264_parser_t *p, const uint8_t *data, size_t len);
void h264_flush(h264_parser_t *p); /* hết luồng: phát nốt khung cuối */
void h264_free(h264_parser_t *p);

#endif
