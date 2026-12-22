/* detector.c – xem mô tả thuật toán trong detector.h
 *
 * VỊ TRÍ TRONG HỆ THỐNG:
 *
 *   imu.c sample_loop()  -- mỗi 10 ms: (t, ax, ay, az) -->  detector_update()  (file này)
 *                                                               |
 *                          trả 1 + event_t (crash / brake)  <---'
 *                              |
 *                              v
 *                          eventclip_trigger() -> clip 15 s trước + 15 s sau
 *
 * BÊN TRONG detector_update(), mỗi mẫu đi qua 4 bước (đánh số giống trong code):
 *   1. hiệu chỉnh  : 200 mẫu đầu chỉ cộng dồn để tìm g0 (vector số đo lúc đứng yên), chưa phát hiện gì
 *   2. trọng lực   : đứng yên thì kéo g0 từ từ theo số đo (hộp bị xoay lệch thì g0 tự sửa)
 *   3. tín hiệu    : a_dyn = a - g0 (bỏ trọng lực) -> mag, ΔV 150 ms, gia tốc dọc đã lọc long_f
 *                    -> crash = ΔV đủ lớn;  braking = long_f đủ âm
 *   4. trạng thái  : từ crash / braking quyết định có báo sự kiện không (IDLE / BRAKE_CANDIDATE / COOLDOWN)
 *
 * KÝ HIỆU C MỚI TRONG FILE (thêm vào bảng ở gps.c, imu.c):
 *   #define TÊN giá_trị   thay chữ TÊN bằng giá trị trước khi biên dịch (hằng số)
 *   1e-6                  cách viết số khoa học: 1 x 10^-6 = 0.000001
 *   a += b                viết tắt của a = a + b  (tương tự -=)
 *   ++x                   tăng x thêm 1 RỒI mới dùng giá trị mới (x++ thì dùng giá trị cũ rồi mới tăng)
 *   a % b                 phần dư của a chia b: 15 % 15 = 0, 7 % 15 = 7 -> dùng để "quay vòng" chỉ số mảng
 *   *d = *p (struct)      gán struct: chép TẤT CẢ các trường một lần
 *   const double x = ...  biến chỉ gán 1 lần, không được sửa về sau
 */
#include "detector.h"

#include <math.h>   // sqrt (căn bậc 2), fabs (trị tuyệt đối số thực), lround (làm tròn ra số nguyên gần nhất)
#include <string.h> // memset, memcpy

#define T_EPS 1e-6           /* bù sai số làm tròn khi so thời gian (0.30 có thể thành 0.2999999) */
// (máy tính lưu 0.01 không chính xác tuyệt đối; cộng 30 lần 0.01 có thể ra 0.29999999. So ">= 0.3" sẽ trễ
//  mất 1 mẫu. Trừ đi 1 phần triệu giây thì so đúng như ý)
#define G_MS2 9.80665        /* 1 g = 9.80665 m/s² */
#define MS_TO_KMH 3.6        // 1 m/s = 3.6 km/h

/*
 * detector_default_params – điền các ngưỡng mặc định
 *
 * Input : p = địa chỉ struct cần điền
 * Output: không có (kết quả nằm trong *p)
 * Ai gọi: config.c lúc bắt đầu đọc cấu hình. Sau đó mục [imu], [detector] trong dashcam.ini ghi đè
 *         lên các giá trị này (dòng nào không có trong ini thì giữ mặc định ở đây)
 */
void detector_default_params(detector_params_t *p)
{
    p->rate_hz = 100.0;         // 100 mẫu/giây
    p->calib_s = 2.0;           // 2 s đầu để yên để hiệu chỉnh
    p->crash_dv_kmh = 8.0;     /* 49 CFR 563: ΔV >= 8 km/h ... */
    p->crash_window_s = 0.150; /* ... trong 150 ms */
    // (49 CFR 563 = quy định của Mỹ cho hộp đen ô tô (EDR): vận tốc DỌC đổi >= 8 km/h trong 150 ms thì ghi sự kiện.
    //  Code này dùng độ lớn ΔV cả 3 trục, nên cú xóc theo chiều đứng (ổ gà) cũng góp vào – mục A14 trong review)
    p->brake_g = -0.45;        /* Simons-Morton et al. 2012 */ // nghiên cứu về phanh gấp của lái xe; config đang hạ xuống -0.35
    p->brake_min_s = 0.300;     // phanh phải kéo dài >= 0.3 s
    p->lpf_alpha = 0.2;         // lọc gia tốc dọc, cắt khoảng 4 Hz ở 100 Hz mẫu
    p->cooldown_s = 10.0;       // sau sự kiện, 10 s không báo sự kiện mới
    p->still_g = 0.05;          // dao động dưới 0.05 g thì coi là đứng yên
    p->gravity_tau_s = 2.0;     // tốc độ kéo g0 khi đứng yên
    p->long_axis = 0;           // trục x của chip dọc theo hướng xe chạy
    p->long_sign = 1;           // chiều + của x hướng về phía trước
}

/*
 * detector_init – chuẩn bị bộ phát hiện để bắt đầu nhận mẫu
 *
 * Input : d = bộ phát hiện cần chuẩn bị
 *         p = các ngưỡng (thường là &cfg->det, đã đọc từ config)
 * Output: không có (kết quả nằm trong *d: state = IDLE, ready = 0, các số suy ra đã tính sẵn)
 * Ai gọi: run() trong imu.c (1 lần khi thread IMU bắt đầu), mô hình SystemC
 *
 * Tính sẵn ở đây những số chỉ phụ thuộc ngưỡng, để detector_update (gọi 100 lần/giây) khỏi tính lại.
 * models/simulink/dashcam_params.m tính đúng các số này theo cùng công thức.
 */
void detector_init(detector_t *d, const detector_params_t *p)
{
    memset(d, 0, sizeof(*d)); // xóa sạch mọi trường về 0: tổng, cửa sổ, bộ đếm, ready = 0...
    d->p = *p;                // chép nguyên struct ngưỡng vào d (gán struct = chép tất cả các trường)
    d->state = DET_IDLE;      // (DET_IDLE = 0, memset đã làm rồi; viết ra cho rõ ý)
    // số mẫu cần để hiệu chỉnh: 2 s x 100 Hz = 200. lround làm tròn (vd 199.9999 -> 200), (int) đổi kiểu
    d->calib_target = (int)lround(p->calib_s * p->rate_hz);
    if (d->calib_target < 1) d->calib_target = 1; // config ghi calib_s = 0 thì vẫn cần ít nhất 1 mẫu
    // số mẫu trong cửa sổ ΔV: 0.150 s x 100 Hz = 15. Giới hạn trong 1..256 để không ghi ra ngoài mảng win
    d->win_n = (int)lround(p->crash_window_s * p->rate_hz);
    if (d->win_n < 1) d->win_n = 1;
    if (d->win_n > DET_MAX_WIN) d->win_n = DET_MAX_WIN;
    // beta = mỗi mẫu đứng yên, g0 nhích về số đo bao nhiêu phần: 1 / (2 s x 100) = 0.005 (0.5 %).
    // gravity_tau_s = 0 thì beta = 0 = tắt theo dõi trọng lực (tránh chia cho 0)
    d->beta = p->gravity_tau_s > 0 ? 1.0 / (p->gravity_tau_s * p->rate_hz) : 0.0;
}

/*
 * fire – ghi nhận 1 sự kiện: điền *ev, tăng bộ đếm, chuyển sang COOLDOWN
 *
 * Input : d     = bộ phát hiện
 *         t     = thời điểm phát hiện (s)
 *         kind  = EVT_CRASH hoặc EVT_BRAKE
 *         onset = lúc hiện tượng bắt đầu (crash: = t; brake: lúc bắt đầu phanh)
 *         peak  = độ lớn để báo (crash: mag; brake: long_f âm nhất)
 *         dv    = ΔV (crash) hoặc 0 (brake)
 *         ev    = nơi điền kết quả (do người gọi detector_update đưa vào)
 * Output: không có (kết quả nằm trong *ev và *d)
 * Ai gọi: detector_update(), bước 4
 *
 * Viết thành hàm riêng vì crash và brake đều cần đúng các bước này; "static" = chỉ dùng trong file này.
 */
static void fire(detector_t *d, double t, evt_kind_t kind, double onset, double peak, double dv, event_t *ev)
{
    ev->t = t;
    ev->kind = kind;
    ev->onset = onset;
    ev->peak_g = peak;
    ev->dv_kmh = dv;
    d->events++;
    d->state = DET_COOLDOWN; /* EVENT là trạng thái tức thời */
    // (sơ đồ trong detector.h có trạng thái EVENT, nhưng nó chỉ tồn tại "trong nháy mắt",
    //  nên code nhảy thẳng sang COOLDOWN. Vì vậy case DET_EVENT ở bước 4 không bao giờ chạy tới)
    d->t_cool = t; // COOLDOWN bắt đầu tính từ bây giờ
}

// norm3 – độ dài của vector 3 chiều: căn(x² + y² + z²). Vd {0, 0, 1} -> 1; {0.6, 0, 0.8} -> 1.
// Input: v = mảng 3 số. Output: độ dài. Ai gọi: detector_update (bước 1, 2, 3)
static double norm3(const double v[3]) { return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

/*
 * detector_update – đưa 1 mẫu gia tốc vào, quyết định có sự kiện không
 *
 * Input : d          = bộ phát hiện (đã detector_init). Hàm đọc và CẬP NHẬT trạng thái trong d
 *         t          = thời điểm của mẫu (s, giờ mono). imu.c truyền mốc đã định, cách đều 0.01 s
 *         ax, ay, az = gia tốc 3 trục (g), gồm cả trọng lực
 *         ev         = nơi điền sự kiện nếu có
 * Output: 1 = có sự kiện MỚI (đã điền *ev); 0 = không có (không đụng tới *ev).
 *         Sau mỗi lần gọi, d->mag, d->dv_kmh, d->long_f là tín hiệu của mẫu này (để vẽ / so sánh)
 * Ai gọi: sample_loop() trong imu.c, 100 lần/giây; mô hình SystemC (với dữ liệu ghi sẵn)
 */
int detector_update(detector_t *d, double t, double ax, double ay, double az, event_t *ev)
{
    const double a[3] = {ax, ay, az}; // gom 3 số vào mảng để dùng vòng for cho cả 3 trục

    /* 1. Hiệu chỉnh ban đầu */
    // chưa ready: chỉ cộng dồn mẫu, chưa phát hiện gì. Mỗi trục cộng riêng: sum[0] += ax, sum[1] += ay, sum[2] += az
    if (!d->ready) {
        for (int i = 0; i < 3; i++) d->sum[i] += a[i];
        // ++d->calib_n: tăng bộ đếm trước rồi so. Đủ 200 mẫu thì: g0 = tổng / 200 = trung bình từng trục
        if (++d->calib_n >= d->calib_target) {
            for (int i = 0; i < 3; i++) d->g0[i] = d->sum[i] / d->calib_n;
            d->g0_mag = norm3(d->g0); // độ dài g0 ≈ 1 g; dùng làm mốc so ở bước 2, không đổi về sau
            d->ready = 1;             // từ mẫu sau trở đi đi qua bước 2–4
        }
        // ghi nhớ mẫu này làm "mẫu trước" cho bước 2. memcpy(đích, nguồn, số byte): chép cả mảng 3 số
        memcpy(d->prev, a, sizeof d->prev);
        d->mag = d->dv_kmh = d->long_f = 0.0; // gán từ phải sang trái: cả 3 bằng 0
        return 0;
        // LƯU Ý: không kiểm tra thiết bị có thật sự đứng yên lúc này không. Xe đang chạy mà hiệu chỉnh
        // thì g0 lệch, sau đó dễ báo sai (mục A13 trong review)
    }

    /* 2. Theo dõi trọng lực khi đứng yên */
    // step = mẫu này trừ mẫu trước, từng trục. |step| nhỏ = số đo gần như không đổi
    double step[3] = {a[0] - d->prev[0], a[1] - d->prev[1], a[2] - d->prev[2]};
    // still = 1 khi CẢ HAI: độ lớn gia tốc lệch khỏi |g0| dưới 0.05 g, VÀ bước nhảy dưới 0.05 g
    const int still = fabs(norm3(a) - d->g0_mag) < d->p.still_g && norm3(step) < d->p.still_g;
    // đứng yên (và chưa tắt tính năng) thì kéo g0 về phía a: mỗi mẫu đi 0.5 % quãng còn lại.
    // Đây cũng là một bộ lọc IIR, giống long_f ở bước 3 nhưng chậm hơn nhiều (~2 s)
    // LƯU Ý: phanh đều nhẹ (khoảng 0.3 g) thì |a| ≈ 1.04 g, vẫn lọt điều kiện still, g0 bị kéo theo
    // và "ăn" mất một phần gia tốc phanh (mục A12 trong review)
    if (still && d->beta > 0)
        for (int i = 0; i < 3; i++) d->g0[i] += d->beta * (a[i] - d->g0[i]);
    memcpy(d->prev, a, sizeof d->prev); // mẫu này thành "mẫu trước" của lần gọi sau

    /* 3. Tín hiệu */
    // gia tốc động = số đo trừ trọng lực. Đứng yên -> ~0; phanh -> trục dọc âm; va chạm -> vọt lên
    double dyn[3];
    for (int i = 0; i < 3; i++) dyn[i] = a[i] - d->g0[i];
    d->mag = norm3(dyn); // độ lớn gia tốc động (g), báo kèm sự kiện crash

    /* ΔV: tổng chạy của W mẫu gần nhất (cộng mẫu mới, trừ mẫu cũ nhất) */
    // Mảng vòng 15 ô. win_pos chỉ ô cũ nhất (sắp bị ghi đè). Thay vì cộng lại 15 số mỗi lần, giữ sẵn tổng
    // win_sum: trừ mẫu cũ nhất sắp bị bỏ, cộng mẫu mới. Ví dụ 1 trục, cửa sổ 3 ô: [2, 5, 1] tổng 8;
    // mẫu mới 4 ghi đè ô chứa 2 -> [4, 5, 1], tổng = 8 - 2 + 4 = 10
    double *slot = d->win[d->win_pos]; // con trỏ tới ô (3 số) sẽ ghi. d->win[k] là mảng 3 số của ô k
    for (int i = 0; i < 3; i++) {
        if (d->win_fill == d->win_n) d->win_sum[i] -= slot[i]; // cửa sổ đã đầy: bỏ mẫu cũ khỏi tổng (chưa đầy thì ô đang trống)
        slot[i] = dyn[i];                                      // ghi mẫu mới vào ô
        d->win_sum[i] += dyn[i];                               // thêm mẫu mới vào tổng
    }
    if (d->win_fill < d->win_n) d->win_fill++; // 15 mẫu đầu: đếm số ô đã có dữ liệu
    d->win_pos = (d->win_pos + 1) % d->win_n;  // sang ô kế; tới ô 15 thì % đưa về ô 0 (quay vòng)
    // ΔV (km/h) = |tổng a_dyn| (g) x 9.80665 (-> m/s²) / 100 (x dt -> m/s) x 3.6 (-> km/h)
    // Dùng độ dài vector tổng của 3 trục: không cần biết hướng va chạm
    d->dv_kmh = norm3(d->win_sum) * G_MS2 / d->p.rate_hz * MS_TO_KMH;

    // gia tốc dọc: lấy trục dọc (long_axis), nhân dấu (long_sign) để + luôn là hướng tiến của xe
    const double a_long = d->p.long_sign * dyn[d->p.long_axis];
    // long_f: là a_long đã làm mượt dùng để so với brake_g để quyết định
    // lọc IIR bậc 1: long_f nhích 20 % về phía a_long mỗi mẫu. Rung nhanh (lên xuống liên tục) bị san phẳng,
    // phanh thật (kéo dài hàng trăm ms) thì long_f bám theo kịp. Ví dụ long_f = 0, a_long đột ngột = -0.5:
    // mẫu 1: -0.1, mẫu 2: -0.18, mẫu 3: -0.244 ... sau khoảng 10 mẫu (0.1 s) gần tới -0.5
    d->long_f += d->p.lpf_alpha * (a_long - d->long_f);

    const int crash = d->dv_kmh >= d->p.crash_dv_kmh; // 1 = ΔV trong 150 ms vượt ngưỡng (8 km/h, demo 5)
    const int braking = d->long_f < d->p.brake_g;     // 1 = đang giảm tốc mạnh hơn ngưỡng (vd < -0.35 g)
    int fired = 0;                                    // giá trị trả về: có sự kiện mới trong mẫu này không

    /* 4. Máy trạng thái */
    switch (d->state) {
    case DET_IDLE: //detector IDLE
    case DET_BRAKE_CANDIDATE:
        // 2 case viết liền nhau = cả 2 trạng thái cùng chạy đoạn code dưới (không có break ở giữa)
        if (crash) { // va chạm luôn được ưu tiên, kể cả khi đang chờ xác nhận phanh
            fire(d, t, EVT_CRASH, t, d->mag, d->dv_kmh, ev);
            fired = 1;
        } else if (!braking) { // không phanh (hoặc vừa nhả phanh trước khi đủ 0.3 s) -> về IDLE, không báo gì
            d->state = DET_IDLE;
        } else if (d->state == DET_IDLE) { /* bắt đầu phanh */
            d->state = DET_BRAKE_CANDIDATE; // chưa báo ngay: chờ xem có kéo dài đủ không
            d->t_cand = t;                  // nhớ lúc bắt đầu phanh
            d->brake_peak = d->long_f;
        } else { /* đang phanh: chờ đủ brake_min_s */
            if (d->long_f < d->brake_peak) d->brake_peak = d->long_f; // nhớ giá trị âm nhất (phanh mạnh nhất)
            if (t - d->t_cand >= d->p.brake_min_s - T_EPS) { // đã phanh liên tục >= 0.3 s -> phanh gấp
                fire(d, t, EVT_BRAKE, d->t_cand, d->brake_peak, 0.0, ev);
                fired = 1;
            }
        }
        break;
    case DET_COOLDOWN:
        // đang trong 10 s sau sự kiện: không báo sự kiện mới (phanh bị bỏ qua hoàn toàn)
        if (crash) {
            d->t_cool = t; /* gộp: đếm lại cooldown */ // còn va chạm thì kéo dài COOLDOWN thêm 10 s tính từ giờ
            // Chỉ đếm khi crash vừa chuyển 0 -> 1 (mẫu trước chưa crash) = một cú va MỚI.
            // imu.c thấy merged tăng thì báo eventclip để clip quay thêm
            if (!d->prev_crash) d->merged++; //nếu mẫu trước chưa crash=1 thì tăng merged, nếu ko check pre_crash 
            //thì nếu 2 cú crash liên tiếp sẽ vị cộng dồn vô hạn
        } else if (t - d->t_cool >= d->p.cooldown_s - T_EPS) { // yên ổn đủ 10 s -> về bình thường
            d->state = DET_IDLE;
        }
        break;
    // case DET_EVENT: // không bao giờ tới (fire() nhảy thẳng sang COOLDOWN); giữ cho khớp sơ đồ và mô hình
    //     d->state = DET_COOLDOWN;
    //     break;
    }
    d->prev_crash = crash; // nhớ cho mẫu sau
    return fired;
}

// event_kind_name – đổi loại sự kiện thành chữ để in log / đặt tên file
//   Input: k = EVT_CRASH / EVT_BRAKE / khác. Output: "crash" / "brake" / "none" (chuỗi cố định, không cần free)
//   Ai gọi: eventclip.c (events.log, tên clip evt_..._crash), mô hình SystemC
const char *event_kind_name(evt_kind_t k)
{
    // 2 toán tử ? : lồng nhau, đọc như if / else if / else:
    //   k là CRASH ? "crash" : (k là BRAKE ? "brake" : "none")
    return k == EVT_CRASH ? "crash" : k == EVT_BRAKE ? "brake" : "none";
}

// detector_axis_from_name – đổi tên trục trong config ("x", "Y"...) thành số 0 / 1 / 2
//   Input: name = chuỗi, vd "x". Output: 0 (x), 1 (y), 2 (z); -1 nếu không hợp lệ
//   Ai gọi: config.c khi đọc long_axis trong [detector]; trả -1 thì config báo lỗi
int detector_axis_from_name(const char *name)
{
    // không hợp lệ nếu: name là NULL, HOẶC chuỗi rỗng (ký tự đầu là 0), HOẶC dài hơn 1 ký tự (ký tự thứ 2 khác 0)
    if (!name || !name[0] || name[1]) return -1;
    switch (name[0]) {
    case 'x': case 'X': return 0; // 2 case liền nhau: chữ thường hay hoa đều được
    case 'y': case 'Y': return 1;
    case 'z': case 'Z': return 2;
    default: return -1;
    }
}
