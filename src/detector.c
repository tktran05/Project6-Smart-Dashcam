/* detector.c – xem mô tả thuật toán trong detector.h */
#include "detector.h"

#include <math.h>
#include <string.h>

#define T_EPS 1e-6           /* bù sai số làm tròn khi so thời gian (0.30 có thể thành 0.2999999) */
#define G_MS2 9.80665        /* 1 g = 9.80665 m/s² */
#define MS_TO_KMH 3.6

void detector_default_params(detector_params_t *p)
{
    p->rate_hz = 100.0;
    p->calib_s = 2.0;
    p->crash_dv_kmh = 8.0;     /* 49 CFR 563: ΔV >= 8 km/h ... */
    p->crash_window_s = 0.150; /* ... trong 150 ms */
    p->brake_g = -0.45;        /* Simons-Morton et al. 2012 */
    p->brake_min_s = 0.300;
    p->lpf_alpha = 0.2;
    p->cooldown_s = 10.0;
    p->still_g = 0.05;
    p->gravity_tau_s = 2.0;
    p->long_axis = 0;
    p->long_sign = 1;
}

void detector_init(detector_t *d, const detector_params_t *p)
{
    memset(d, 0, sizeof(*d));
    d->p = *p;
    d->state = DET_IDLE;
    d->calib_target = (int)lround(p->calib_s * p->rate_hz);
    if (d->calib_target < 1) d->calib_target = 1;
    d->win_n = (int)lround(p->crash_window_s * p->rate_hz);
    if (d->win_n < 1) d->win_n = 1;
    if (d->win_n > DET_MAX_WIN) d->win_n = DET_MAX_WIN;
    d->beta = p->gravity_tau_s > 0 ? 1.0 / (p->gravity_tau_s * p->rate_hz) : 0.0;
}

static void fire(detector_t *d, double t, evt_kind_t kind, double onset, double peak, double dv, event_t *ev)
{
    ev->t = t;
    ev->kind = kind;
    ev->onset = onset;
    ev->peak_g = peak;
    ev->dv_kmh = dv;
    d->events++;
    d->state = DET_COOLDOWN; /* EVENT là trạng thái tức thời */
    d->t_cool = t;
}

static double norm3(const double v[3]) { return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

int detector_update(detector_t *d, double t, double ax, double ay, double az, event_t *ev)
{
    const double a[3] = {ax, ay, az};

    /* 1. Hiệu chỉnh ban đầu */
    if (!d->ready) {
        for (int i = 0; i < 3; i++) d->sum[i] += a[i];
        if (++d->calib_n >= d->calib_target) {
            for (int i = 0; i < 3; i++) d->g0[i] = d->sum[i] / d->calib_n;
            d->g0_mag = norm3(d->g0);
            d->ready = 1;
        }
        memcpy(d->prev, a, sizeof d->prev);
        d->mag = d->dv_kmh = d->long_f = 0.0;
        return 0;
    }

    /* 2. Theo dõi trọng lực khi đứng yên */
    double step[3] = {a[0] - d->prev[0], a[1] - d->prev[1], a[2] - d->prev[2]};
    const int still = fabs(norm3(a) - d->g0_mag) < d->p.still_g && norm3(step) < d->p.still_g;
    if (still && d->beta > 0)
        for (int i = 0; i < 3; i++) d->g0[i] += d->beta * (a[i] - d->g0[i]);
    memcpy(d->prev, a, sizeof d->prev);

    /* 3. Tín hiệu */
    double dyn[3];
    for (int i = 0; i < 3; i++) dyn[i] = a[i] - d->g0[i];
    d->mag = norm3(dyn);

    /* ΔV: tổng chạy của W mẫu gần nhất (cộng mẫu mới, trừ mẫu cũ nhất) */
    double *slot = d->win[d->win_pos];
    for (int i = 0; i < 3; i++) {
        if (d->win_fill == d->win_n) d->win_sum[i] -= slot[i];
        slot[i] = dyn[i];
        d->win_sum[i] += dyn[i];
    }
    if (d->win_fill < d->win_n) d->win_fill++;
    d->win_pos = (d->win_pos + 1) % d->win_n;
    d->dv_kmh = norm3(d->win_sum) * G_MS2 / d->p.rate_hz * MS_TO_KMH;

    const double a_long = d->p.long_sign * dyn[d->p.long_axis];
    d->long_f += d->p.lpf_alpha * (a_long - d->long_f);

    const int crash = d->dv_kmh >= d->p.crash_dv_kmh;
    const int braking = d->long_f < d->p.brake_g;
    int fired = 0;

    /* 4. Máy trạng thái */
    switch (d->state) {
    case DET_IDLE:
    case DET_BRAKE_CANDIDATE:
        if (crash) {
            fire(d, t, EVT_CRASH, t, d->mag, d->dv_kmh, ev);
            fired = 1;
        } else if (!braking) {
            d->state = DET_IDLE;
        } else if (d->state == DET_IDLE) { /* bắt đầu phanh */
            d->state = DET_BRAKE_CANDIDATE;
            d->t_cand = t;
            d->brake_peak = d->long_f;
        } else { /* đang phanh: chờ đủ brake_min_s */
            if (d->long_f < d->brake_peak) d->brake_peak = d->long_f;
            if (t - d->t_cand >= d->p.brake_min_s - T_EPS) {
                fire(d, t, EVT_BRAKE, d->t_cand, d->brake_peak, 0.0, ev);
                fired = 1;
            }
        }
        break;
    case DET_COOLDOWN:
        if (crash) {
            d->t_cool = t; /* gộp: đếm lại cooldown */
            if (!d->prev_crash) d->merged++;
        } else if (t - d->t_cool >= d->p.cooldown_s - T_EPS) {
            d->state = DET_IDLE;
        }
        break;
    case DET_EVENT:
        d->state = DET_COOLDOWN;
        break;
    }
    d->prev_crash = crash;
    return fired;
}

const char *event_kind_name(evt_kind_t k)
{
    return k == EVT_CRASH ? "crash" : k == EVT_BRAKE ? "brake" : "none";
}

int detector_axis_from_name(const char *name)
{
    if (!name || !name[0] || name[1]) return -1;
    switch (name[0]) {
    case 'x': case 'X': return 0;
    case 'y': case 'Y': return 1;
    case 'z': case 'Z': return 2;
    default: return -1;
    }
}
