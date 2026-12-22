/*
 * detector.h – bộ phát hiện sự kiện (va chạm / phanh gấp) từ gia tốc 3 trục.
 *
 * C thuần, không phụ thuộc phần cứng hay hệ điều hành: dùng chung cho
 *   - chương trình trên Pi (dashcam),
 *   - mô hình SystemC (models/systemc, gọi qua extern "C"),
 *   - mô hình Simulink dựng lại đúng các bước này (models/simulink).
 * ("không phụ thuộc phần cứng" = file này không đọc chip, không mở file, không tạo thread. Nó chỉ nhận
 *  số vào, trả số ra. Nhờ vậy cùng một code chạy được trên Pi, trên laptop, trong SystemC, và kiểm thử
 *  bằng dữ liệu ghi sẵn mà không cần chip thật.)
 *
 * AI DÙNG FILE NÀY?
 *   imu.c       : run() gọi detector_init() 1 lần; sample_loop() gọi detector_update() 100 lần/giây,
 *                 trả 1 thì gửi sự kiện sang eventclip. Còn đọc d->merged, d->mag, d->dv_kmh, d->ready
 *   config.c    : detector_default_params() để có giá trị mặc định, rồi ghi đè bằng mục [detector]
 *                 trong config/dashcam.ini; detector_axis_from_name() đổi "x" -> 0 cho long_axis
 *   eventclip.c : event_kind_name() để in "crash" / "brake" vào log và tên file clip
 *   models/systemc/dashcam_model.cpp : chạy cùng detector trên dữ liệu IMU ghi sẵn
 *
 * Đơn vị: gia tốc tính bằng g (1 g = 9.81 m/s², đúng bằng trọng lực), thời gian bằng giây (giờ mono).
 *
 * Thuật toán (mỗi mẫu IMU, dt = 1/rate_hz):
 *   1. Hiệu chỉnh: N mẫu đầu (N = calib_s * rate_hz) -> g0 = trung bình (trọng lực + offset).
 *      (2 s x 100 Hz = 200 mẫu. Để yên thì chip chỉ đo trọng lực + sai lệch riêng của chip (offset),
 *       nên trung bình 200 mẫu chính là "vector số đo khi đứng yên". Phải để yên lúc này)
 *   2. Theo dõi trọng lực: nếu thiết bị ĐỨNG YÊN
 *        | |a| - |g0| | < still_g   và   |a[k] - a[k-1]| < still_g
 *      thì g0 += beta * (a - g0), beta = dt / gravity_tau_s   (sửa lệch khi hộp bị xoay)
 *      (|v| = độ dài vector v = căn(x² + y² + z²). Điều kiện 1: độ lớn gia tốc vẫn ≈ 1 g; điều kiện 2:
 *       hai mẫu liền nhau gần như bằng nhau. Cả hai đúng thì coi như đứng yên, kéo g0 từ từ về số đo hiện tại)
 *   3. a_dyn  = a - g0                         (gia tốc động, ~0 khi đứng yên)
 *      mag    = |a_dyn|                        (để báo đỉnh g)
 *      dv     = | Σ a_dyn (W mẫu gần nhất) | * 9.80665 * dt * 3.6   [km/h]
 *               W = crash_window_s * rate_hz   (ΔV trong 150 ms – tiêu chuẩn EDR 49 CFR 563)
 *      (ΔV = vận tốc thay đổi bao nhiêu = tích phân gia tốc theo thời gian ≈ tổng (gia tốc x dt).
 *       x 9.80665 đổi g -> m/s², x 3.6 đổi m/s -> km/h. W = 0.15 x 100 = 15 mẫu.
 *       Ví dụ: giảm tốc đều 1 g trong 150 ms -> 15 x 1 x 9.80665 x 0.01 x 3.6 = 5.3 km/h)
 *      a_long = sign * a_dyn[axis] -> lọc IIR: long_f += alpha * (a_long - long_f)
 *      (a_long = gia tốc dọc theo hướng xe chạy, + là tăng tốc, - là giảm tốc.
 *       Lọc IIR làm mượt rung: mỗi mẫu chỉ nhích long_f đi 20 % khoảng cách tới giá trị mới)
 *   4. crash   = dv >= crash_dv_kmh
 *      braking = long_f < brake_g
 *      (brake_g âm: -0.35 trong config nghĩa là đang giảm tốc mạnh hơn 0.35 g)
 *   5. Máy trạng thái:
 *      IDLE            -- crash -----------------------------------> EVENT(crash)
 *      IDLE            -- braking ---------------------------------> BRAKE_CANDIDATE
 *      BRAKE_CANDIDATE -- crash -----------------------------------> EVENT(crash)
 *      BRAKE_CANDIDATE -- !braking --------------------------------> IDLE
 *      BRAKE_CANDIDATE -- giữ >= brake_min ------------------------> EVENT(brake)
 *      EVENT           -- (tức thời) ------------------------------> COOLDOWN
 *      COOLDOWN        -- crash: gộp, đếm lại cooldown ------------> COOLDOWN
 *      COOLDOWN        -- hết cooldown_s --------------------------> IDLE
 *      (máy trạng thái = biến state chỉ nhận vài giá trị; mỗi mẫu, tùy state hiện tại và tín hiệu
 *       mà chuyển sang state khác. Phanh phải kéo dài đủ brake_min (0.3 s) mới tính, để một cú xóc
 *       ngắn không bị coi là phanh. COOLDOWN 10 s để 1 vụ va chạm không đẻ ra nhiều clip)
 */

// include guard: xem giải thích ở gps.h
#ifndef DETECTOR_H
#define DETECTOR_H

// Khối này để file C++ (mô hình SystemC) dùng được code C.
// __cplusplus chỉ được define khi trình biên dịch C++ đọc file. Khi đó thêm extern "C" { ... } để C++
// gọi hàm theo kiểu C (C++ đổi tên hàm khi biên dịch, không có dòng này sẽ báo lỗi "không tìm thấy hàm").
// Trình biên dịch C (gcc với file .c) bỏ qua khối này.
#ifdef __cplusplus
extern "C" {
#endif

#define DET_MAX_WIN 256 /* số mẫu tối đa của cửa sổ ΔV */
// (#define = thay chữ: mọi chỗ viết DET_MAX_WIN được thay bằng 256 trước khi biên dịch.
//  Mảng trong struct phải có kích thước cố định, nên đặt trước tối đa 256; thực tế chỉ dùng 15)

// enum: đặt tên cho các số nguyên. typedef ... det_state_t: đặt tên kiểu, khai báo "det_state_t s;" như int
typedef enum { DET_IDLE = 0, DET_BRAKE_CANDIDATE = 1, DET_EVENT = 2, DET_COOLDOWN = 3 } det_state_t;
// các trạng thái: IDLE = bình thường; BRAKE_CANDIDATE = đang phanh, chờ xem có đủ lâu không;
// EVENT = vừa có sự kiện (thực tế code nhảy thẳng sang COOLDOWN, xem fire() trong detector.c);
// COOLDOWN = vừa có sự kiện, tạm không báo sự kiện mới
typedef enum { EVT_NONE = 0, EVT_CRASH = 1, EVT_BRAKE = 2 } evt_kind_t; // loại sự kiện: không có / va chạm / phanh gấp

/*
 * detector_params_t – các ngưỡng và cài đặt của bộ phát hiện (chỉ đọc, không đổi khi đang chạy).
 * Giá trị mặc định ở detector_default_params(); config.c ghi đè bằng mục [imu] và [detector] trong
 * config/dashcam.ini (ini ghi ms thì config.c chia 1000 ra s). demo_mode = 1 thì crash_dv_kmh = demo_crash_dv_kmh (5).
 */
typedef struct {
    double rate_hz;        /* tần số mẫu IMU (Hz) */                       // 100: mỗi giây gọi detector_update 100 lần
    double calib_s;        /* thời gian hiệu chỉnh ban đầu (s) */          // 2 s đầu phải để yên
    double crash_dv_kmh;   /* va chạm: ΔV (km/h) ... */                    // 8 (demo: 5)
    double crash_window_s; /* ... trong cửa sổ này (s) */                  // 0.150
    double brake_g;        /* ngưỡng phanh (g, số âm) */                   // mặc định -0.45, config đang đặt -0.35
    double brake_min_s;    /* thời gian phanh tối thiểu (s) */             // 0.300
    double lpf_alpha;      /* hệ số lọc IIR cho gia tốc dọc */             // 0.2; càng nhỏ càng mượt nhưng càng chậm
    double cooldown_s;     /* thời gian gộp (s) */                         // 10
    double still_g;        /* ngưỡng "đứng yên" để cập nhật trọng lực (g) */ // 0.05
    double gravity_tau_s;  /* hằng số thời gian cập nhật trọng lực (s); 0 = tắt */ // 2: sau ~2 s đứng yên g0 đi được ~63 % quãng đường tới giá trị mới
    int long_axis;         /* 0 = x, 1 = y, 2 = z */                       // trục nào của chip nằm dọc theo hướng xe chạy
    int long_sign;         /* +1 / -1 */                                   // +1 nếu chiều dương của trục đó chỉ về phía trước
} detector_params_t;

/*
 * event_t – một sự kiện detector vừa phát hiện. detector_update() điền vào khi trả 1.
 * imu.c chép t, kind, peak_g, dv_kmh sang clip_event_t để gửi cho eventclip.
 */
typedef struct {
    double t;        /* thời điểm phát hiện (s) */                         // giờ mono, cùng đồng hồ với video -> eventclip biết cắt từ đâu
    double onset;    /* thời điểm hiện tượng bắt đầu (crash = t, brake = lúc vào BRAKE_CANDIDATE) */ // chỉ SystemC in ra; dashcam không dùng
    double peak_g;   /* crash: |a_dyn|; brake: long_f nhỏ nhất */          // crash: |a_dyn| của đúng mẫu phát hiện (chưa chắc là mẫu lớn nhất)
    double dv_kmh;   /* crash: ΔV trong cửa sổ; brake: 0 */
    evt_kind_t kind; // EVT_CRASH hoặc EVT_BRAKE
} event_t;

/*
 * detector_t – toàn bộ "trí nhớ" của bộ phát hiện giữa các lần gọi detector_update().
 * Hàm không dùng biến static bên trong, mọi thứ cần nhớ nằm ở đây -> tạo bao nhiêu detector_t cũng được,
 * chúng không ảnh hưởng nhau (dashcam dùng 1, nằm trong run() của imu.c).
 * Người ngoài chỉ nên ĐỌC các trường, không ghi (imu.c đọc ready, merged, mag, dv_kmh).
 */
typedef struct {
    detector_params_t p; // bản chép các ngưỡng (detector_init chép vào)
    det_state_t state;   // trạng thái hiện tại của máy trạng thái
    /* hiệu chỉnh + theo dõi trọng lực */
    int calib_target, calib_n, ready;
    // calib_target = số mẫu cần để hiệu chỉnh (200); calib_n = đã gom được bao nhiêu; ready = 1 khi gom xong
    double sum[3], g0[3], g0_mag, prev[3], beta;
    // sum = tổng các mẫu lúc hiệu chỉnh; g0 = vector trọng lực (+ offset) hiện tại; g0_mag = độ dài g0 lúc hiệu chỉnh xong
    // (≈ 1 g, không cập nhật về sau); prev = mẫu trước (để tính bước nhảy); beta = hệ số kéo g0 (= 1 / (tau x rate) = 0.005)
    /* cửa sổ ΔV */
    int win_n, win_pos, win_fill;
    // win_n = số mẫu trong cửa sổ (15); win_pos = ô sẽ ghi mẫu kế tiếp (cũng là ô cũ nhất);
    // win_fill = số ô đã có dữ liệu (tăng dần tới win_n rồi giữ nguyên)
    double win[DET_MAX_WIN][3], win_sum[3];
    // win = mảng vòng (ring buffer) chứa a_dyn của 15 mẫu gần nhất, mỗi mẫu 3 trục -> mảng 2 chiều [256][3];
    // win_sum = tổng 15 mẫu đó theo từng trục (giữ sẵn, không phải cộng lại 15 số mỗi lần)
    /* tín hiệu (sau mỗi lần update, dùng để vẽ / so sánh) */
    double mag, dv_kmh, long_f; // giá trị của mẫu mới nhất: |a_dyn| (g), ΔV (km/h), gia tốc dọc đã lọc (g)
    /* máy trạng thái */
    double t_cand, t_cool, brake_peak;
    // t_cand = lúc bắt đầu phanh; t_cool = lúc bắt đầu (hoặc đếm lại) COOLDOWN; brake_peak = long_f âm nhất trong lần phanh này
    int prev_crash; // crash của mẫu trước, để chỉ đếm lúc crash chuyển từ 0 lên 1 (không đếm mỗi mẫu)
    /* thống kê */
    unsigned events, merged;
    // events = số sự kiện đã báo; merged = số cú va chạm MỚI xảy ra trong lúc COOLDOWN (bị gộp vào sự kiện trước).
    // imu.c so merged trước / sau mỗi lần gọi: tăng thì vẫn báo eventclip để clip quay thêm
} detector_t;

// Các hàm (code ở detector.c). Ở đây chỉ có nguyên mẫu: tên, kiểu trả về, kiểu tham số.

// điền *p bằng giá trị mặc định (8 km/h / 150 ms, -0.45 g / 300 ms ...). Ai gọi: config.c, trước khi đọc file ini
void detector_default_params(detector_params_t *p);
// chuẩn bị *d để bắt đầu: xóa sạch, chép ngưỡng, tính các số suy ra (200 mẫu hiệu chỉnh, cửa sổ 15 mẫu, beta).
// Ai gọi: run() trong imu.c (1 lần), mô hình SystemC
void detector_init(detector_t *d, const detector_params_t *p);
/* Đưa 1 mẫu (t giây, gia tốc g). Trả 1 và điền *ev nếu có sự kiện mới, ngược lại trả 0. */
// Ai gọi: sample_loop() trong imu.c, mỗi 10 ms. 2 s đầu (đang hiệu chỉnh) luôn trả 0
int detector_update(detector_t *d, double t, double ax, double ay, double az, event_t *ev);

// EVT_CRASH -> "crash", EVT_BRAKE -> "brake", khác -> "none". Ai gọi: eventclip.c, SystemC
const char *event_kind_name(evt_kind_t k);
int detector_axis_from_name(const char *name); /* "x"/"y"/"z" -> 0/1/2, lỗi -> -1 */ // Ai gọi: config.c (long_axis)

#ifdef __cplusplus
} // đóng khối extern "C" mở ở trên (chỉ khi biên dịch bằng C++)
#endif
#endif // hết include guard
