/*
 * imu.h – MPU-6050 qua I²C (/dev/i2c-N) + luồng 100 Hz chạy bộ phát hiện sự kiện.
 *
 * Luồng IMU: clock_nanosleep đúng nhịp 100 Hz -> đọc gia tốc -> detector_update()
 *            -> có sự kiện thì eventclip_trigger().
 * IMU hỏng giữa chừng: ok = 0 (web báo "Không có"), thử mở lại mỗi 5 s.
 */
#ifndef IMU_H
#define IMU_H

#include <pthread.h>

#include "config.h"
#include "eventclip.h"

typedef struct {
    const config_t *cfg;
    eventclip_t *ec;
    pthread_t th;
    volatile int stop, ok;
} imu_task_t;

int imu_task_start(imu_task_t *t, const config_t *cfg, eventclip_t *ec);
void imu_task_stop(imu_task_t *t);

#endif
