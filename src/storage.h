/*
 * storage.h – quản lý dung lượng thẻ nhớ (xem models/uml/08_activity_rotation.puml).
 *
 * Mỗi lượt (luồng chạy mỗi 5 s):
 *   loop/  : chế độ demo -> giữ tối đa 10 segment (xóa cũ nhất).
 *            thẻ trống < min_free % -> xóa segment CŨ NHẤT (không đụng file đang ghi)
 *            cho đến khi trống >= min_free + 5 % (hai ngưỡng để không xóa lắt nhắt liên tục).
 * Clip sự kiện (events/) KHÔNG bao giờ bị xóa tự động.
 * Tên file có mốc thời gian (seg_YYYYmmdd_HHMMSS) nên sắp theo tên = theo thời gian.
 */
#ifndef STORAGE_H
#define STORAGE_H

#include <pthread.h>
#include <stdint.h>
#include <time.h>

typedef struct {
    char loop_dir[300], events_dir[300];
    int min_free_percent, demo_mode;
    pthread_t th;
    volatile int stop;
} storage_t;

int storage_start(storage_t *s, const char *loop_dir, const char *events_dir, int min_free_percent, int demo_mode);
void storage_stop(storage_t *s);
/* thông tin cho trang trạng thái */
void storage_info(storage_t *s, double *free_percent, uint64_t *loop_bytes, uint64_t *events_bytes, int *n_segments);

typedef struct { char name[256]; uint64_t size; time_t mtime; } file_entry_t;
/* liệt kê file có tên prefix...suffix trong dir, cũ nhất trước; trả số file (người gọi free(*out)) */
int list_files(const char *dir, const char *prefix, const char *suffix, file_entry_t **out);

#endif
