/*
 * exporter.h – xuất clip sự kiện evt_*.h264 thành file xem được.
 *   - MP4: ffmpeg -c copy -movflags +faststart (KHÔNG nén lại, ~0.7 s). Chữ giờ/tốc độ/GPS đã được
 *     in sẵn lên mọi khung lúc quay (OSD trong recorder.c), nên không cần mã hóa lại.
 *   - GPX: đường đi GPS trong khoảng thời gian của clip (mở bằng Google Earth / gpx.studio).
 */
#ifndef EXPORTER_H
#define EXPORTER_H

#include "telemetry.h"

/* stem = đường dẫn không có đuôi, ví dụ .../events/evt_20261210_101500_crash. Trả 0 nếu thành công. */
int exporter_to_mp4(const char *stem, int fps, const char *log_path);
/* tạo stem.gpx; trả 0 nếu có ghi, 1 nếu không có điểm GPS nào hợp lệ */
int exporter_gpx(const char *stem, const telem_t *tel, int n_tel);

#endif
