/* imu.c – MPU-6050 qua /dev/i2c-N + luồng phát hiện sự kiện 100 Hz */
#include "imu.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "timeutil.h"

enum {
    REG_SMPLRT_DIV = 0x19,
    REG_CONFIG = 0x1A,
    REG_ACCEL_CONFIG = 0x1C,
    REG_ACCEL_XOUT_H = 0x3B, /* 6 byte: ax, ay, az (16 bit, byte cao trước) */
    REG_PWR_MGMT_1 = 0x6B,
    REG_WHO_AM_I = 0x75,
};

typedef struct {
    int fd, addr;
    double lsb_per_g;
} imu_t;

static int wr(imu_t *m, unsigned char reg, unsigned char val)
{
    unsigned char b[2] = {reg, val};
    return write(m->fd, b, 2) == 2 ? 0 : -1;
}

/* đọc n byte từ reg trong MỘT giao dịch I²C (repeated start) */
static int rd(imu_t *m, unsigned char reg, unsigned char *buf, int n)
{
    struct i2c_msg msgs[2] = {
        {.addr = (unsigned short)m->addr, .flags = 0, .len = 1, .buf = &reg},
        {.addr = (unsigned short)m->addr, .flags = I2C_M_RD, .len = (unsigned short)n, .buf = buf},
    };
    struct i2c_rdwr_ioctl_data x = {.msgs = msgs, .nmsgs = 2};
    return ioctl(m->fd, I2C_RDWR, &x) == 2 ? 0 : -1;
}

static void imu_close(imu_t *m) { close(m->fd); }

/* Đánh thức, chọn dải đo ±range_g, bật bộ lọc số DLPF, mẫu nội bộ 100 Hz. Trả 0 nếu OK. */
static int imu_open(imu_t *m, int bus, int addr, int range_g, int dlpf)
{
    char dev[32];
    memset(m, 0, sizeof(*m));
    snprintf(dev, sizeof dev, "/dev/i2c-%d", bus);
    m->fd = open(dev, O_RDWR);
    if (m->fd < 0) { perror(dev); return -1; }
    m->addr = addr;
    unsigned char who = 0;
    if (ioctl(m->fd, I2C_SLAVE, addr) < 0 || rd(m, REG_WHO_AM_I, &who, 1)) {
        fprintf(stderr, "[imu] không thấy MPU-6050 ở bus %d, 0x%02x (kiểm tra dây pin 1/3/5/9)\n", bus, addr);
        imu_close(m);
        return -1;
    }
    unsigned char afs;
    switch (range_g) {
    case 2: afs = 0x00; m->lsb_per_g = 16384; break;
    case 4: afs = 0x08; m->lsb_per_g = 8192; break;
    case 16: afs = 0x18; m->lsb_per_g = 2048; break;
    default: afs = 0x10; m->lsb_per_g = 4096; break; /* ±8 g */
    }
    int err = wr(m, REG_PWR_MGMT_1, 0x80);                     /* reset */
    sleep_ms(100);
    err |= wr(m, REG_PWR_MGMT_1, 0x01);                        /* thức dậy, xung nhịp PLL */
    err |= wr(m, REG_CONFIG, (unsigned char)(dlpf & 7));       /* bộ lọc số trong chip */
    err |= wr(m, REG_SMPLRT_DIV, 9);                           /* 1 kHz / (1 + 9) = 100 Hz */
    err |= wr(m, REG_ACCEL_CONFIG, afs);                       /* dải đo */
    sleep_ms(100);                                             /* bỏ qua mẫu đầu sau khi thức dậy */
    if (err) {
        fprintf(stderr, "[imu] lỗi ghi thanh ghi: %s\n", strerror(errno));
        imu_close(m);
        return -1;
    }
    return 0;
}

static int imu_read(imu_t *m, double acc_g[3])
{
    unsigned char b[6];
    if (rd(m, REG_ACCEL_XOUT_H, b, 6)) return -1;
    for (int i = 0; i < 3; i++) acc_g[i] = (short)((b[2 * i] << 8) | b[2 * i + 1]) / m->lsb_per_g;
    return 0;
}

/* ---------------- luồng 100 Hz ---------------- */

/* đọc mẫu và chạy detector tới khi có lệnh dừng, hoặc IMU hỏng liên tục 1 s (lỏng dây) */
static void sample_loop(imu_task_t *t, imu_t *imu, detector_t *d)
{
    const double period = 1.0 / d->p.rate_hz;
    double next = mono_now();
    int bad = 0; /* số lần đọc hỏng liên tiếp */
    while (!t->stop && bad * period < 1.0) {
        next += period;
        double now = mono_now();
        if (now - next > 5 * period) next = now; /* trễ quá thì bắt nhịp lại */
        mono_sleep_until(next);
        double a[3];
        /* cả 3 trục đúng bằng 0: chip vừa mất điện và đang ngủ, cần khởi động lại */
        if (imu_read(imu, a) || (a[0] == 0 && a[1] == 0 && a[2] == 0)) { bad++; continue; }
        bad = 0;
        event_t ev;
        unsigned merged = d->merged;
        if (detector_update(d, next, a[0], a[1], a[2], &ev)) {
            clip_event_t ce = {ev.t, ev.kind, ev.peak_g, ev.dv_kmh};
            eventclip_trigger(t->ec, &ce);
        } else if (d->merged != merged) { /* va chạm thêm trong lúc COOLDOWN: vẫn báo để kéo dài clip */
            clip_event_t ce = {next, EVT_CRASH, d->mag, d->dv_kmh};
            eventclip_trigger(t->ec, &ce);
        }
    }
}

static void *run(void *arg)
{
    imu_task_t *t = arg;
    const config_t *c = t->cfg;
    detector_t d;
    detector_init(&d, &c->det);
    while (!t->stop) {
        imu_t imu;
        if (imu_open(&imu, c->imu_bus, c->imu_addr, c->imu_range_g, c->imu_dlpf) == 0) {
            if (d.ready) printf("[imu] đã kết nối lại\n"); /* giữ g0 cũ, không hiệu chỉnh lại khi xe đang chạy */
            else printf("[imu] MPU-6050 OK – để thiết bị yên %.0f s để hiệu chỉnh\n", c->det.calib_s);
            t->ok = 1;
            sample_loop(t, &imu, &d);
            t->ok = 0;
            imu_close(&imu);
        }
        if (t->stop) break;
        fprintf(stderr, "[imu] không có IMU – vẫn ghi vòng lặp, không có clip sự kiện; thử lại sau 5 s\n");
        for (int i = 0; i < 50 && !t->stop; i++) sleep_ms(100);
    }
    return NULL;
}

int imu_task_start(imu_task_t *t, const config_t *cfg, eventclip_t *ec)
{
    memset(t, 0, sizeof(*t));
    t->cfg = cfg;
    t->ec = ec;
    return pthread_create(&t->th, NULL, run, t);
}

void imu_task_stop(imu_task_t *t)
{
    t->stop = 1;
    pthread_join(t->th, NULL);
}
