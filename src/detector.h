/*
 * detector.h – bộ phát hiện sự kiện (va chạm / phanh gấp) từ gia tốc 3 trục.
 *
 * C thuần, không phụ thuộc phần cứng hay hệ điều hành: dùng chung cho
 *   - chương trình trên Pi (dashcam),
 *   - mô hình SystemC (models/systemc, gọi qua extern "C"),
 *   - mô hình Simulink dựng lại đúng các bước này (models/simulink).
 *
 * Thuật toán (mỗi mẫu IMU, dt = 1/rate_hz):
 *   1. Hiệu chỉnh: N mẫu đầu (N = calib_s * rate_hz) -> g0 = trung bình (trọng lực + offset).
 *   2. Theo dõi trọng lực: nếu thiết bị ĐỨNG YÊN
 *        | |a| - |g0| | < still_g   và   |a[k] - a[k-1]| < still_g
 *      thì g0 += beta * (a - g0), beta = dt / gravity_tau_s   (sửa lệch khi hộp bị xoay)
 *   3. a_dyn  = a - g0                         (gia tốc động, ~0 khi đứng yên)
 *      mag    = |a_dyn|                        (để báo đỉnh g)
 *      dv     = | Σ a_dyn (W mẫu gần nhất) | * 9.80665 * dt * 3.6   [km/h]
 *               W = crash_window_s * rate_hz   (ΔV trong 150 ms – tiêu chuẩn EDR 49 CFR 563)
 *      a_long = sign * a_dyn[axis] -> lọc IIR: long_f += alpha * (a_long - long_f)
 *   4. crash   = dv >= crash_dv_kmh
 *      braking = long_f < brake_g
 *   5. Máy trạng thái:
 *      IDLE            -- crash -----------------------------------> EVENT(crash)
 *      IDLE            -- braking ---------------------------------> BRAKE_CANDIDATE
 *      BRAKE_CANDIDATE -- crash -----------------------------------> EVENT(crash)
 *      BRAKE_CANDIDATE -- !braking --------------------------------> IDLE
 *      BRAKE_CANDIDATE -- giữ >= brake_min ------------------------> EVENT(brake)
 *      EVENT           -- (tức thời) ------------------------------> COOLDOWN
 *      COOLDOWN        -- crash: gộp, đếm lại cooldown ------------> COOLDOWN
 *      COOLDOWN        -- hết cooldown_s --------------------------> IDLE
 */
#ifndef DETECTOR_H
#define DETECTOR_H

#ifdef __cplusplus
extern "C" {
#endif

#define DET_MAX_WIN 256 /* số mẫu tối đa của cửa sổ ΔV */

typedef enum { DET_IDLE = 0, DET_BRAKE_CANDIDATE = 1, DET_EVENT = 2, DET_COOLDOWN = 3 } det_state_t;
typedef enum { EVT_NONE = 0, EVT_CRASH = 1, EVT_BRAKE = 2 } evt_kind_t;

typedef struct {
    double rate_hz;        /* tần số mẫu IMU (Hz) */
    double calib_s;        /* thời gian hiệu chỉnh ban đầu (s) */
    double crash_dv_kmh;   /* va chạm: ΔV (km/h) ... */
    double crash_window_s; /* ... trong cửa sổ này (s) */
    double brake_g;        /* ngưỡng phanh (g, số âm) */
    double brake_min_s;    /* thời gian phanh tối thiểu (s) */
    double lpf_alpha;      /* hệ số lọc IIR cho gia tốc dọc */
    double cooldown_s;     /* thời gian gộp (s) */
    double still_g;        /* ngưỡng "đứng yên" để cập nhật trọng lực (g) */
    double gravity_tau_s;  /* hằng số thời gian cập nhật trọng lực (s); 0 = tắt */
    int long_axis;         /* 0 = x, 1 = y, 2 = z */
    int long_sign;         /* +1 / -1 */
} detector_params_t;

typedef struct {
    double t;        /* thời điểm phát hiện (s) */
    double onset;    /* thời điểm hiện tượng bắt đầu (crash = t, brake = lúc vào BRAKE_CANDIDATE) */
    double peak_g;   /* crash: |a_dyn|; brake: long_f nhỏ nhất */
    double dv_kmh;   /* crash: ΔV trong cửa sổ; brake: 0 */
    evt_kind_t kind;
} event_t;

typedef struct {
    detector_params_t p;
    det_state_t state;
    /* hiệu chỉnh + theo dõi trọng lực */
    int calib_target, calib_n, ready;
    double sum[3], g0[3], g0_mag, prev[3], beta;
    /* cửa sổ ΔV */
    int win_n, win_pos, win_fill;
    double win[DET_MAX_WIN][3], win_sum[3];
    /* tín hiệu (sau mỗi lần update, dùng để vẽ / so sánh) */
    double mag, dv_kmh, long_f;
    /* máy trạng thái */
    double t_cand, t_cool, brake_peak;
    int prev_crash;
    /* thống kê */
    unsigned events, merged;
} detector_t;

void detector_default_params(detector_params_t *p);
void detector_init(detector_t *d, const detector_params_t *p);
/* Đưa 1 mẫu (t giây, gia tốc g). Trả 1 và điền *ev nếu có sự kiện mới, ngược lại trả 0. */
int detector_update(detector_t *d, double t, double ax, double ay, double az, event_t *ev);

const char *event_kind_name(evt_kind_t k);
int detector_axis_from_name(const char *name); /* "x"/"y"/"z" -> 0/1/2, lỗi -> -1 */

#ifdef __cplusplus
}
#endif
#endif
