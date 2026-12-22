/* config.c – đọc config/dashcam.ini
 *
 * Đọc file ini dùng thư viện inih (third_party/inih, chỉ 1 file C). inih tự tách file thành từng dòng
 * "tên = giá trị", bỏ ghi chú sau dấu ; và dấu cách thừa. Với MỖI dòng, nó gọi hàm handler() bên dưới
 * và đưa cho handler: tên mục ("imu"), tên khóa ("addr"), giá trị dạng chữ ("0x68").
 * Việc của handler: nhận ra đó là trường nào trong config_t, đổi chữ thành số, cất vào.
 *
 *   dashcam.ini ──► ini_parse() (inih) ──► handler("imu", "addr", "0x68") ──► c->imu_addr = 0x68
 *                                     ──► handler("gps", "baud", "9600")  ──► c->gps_baud = 9600
 *                                     ──► ...  (mỗi dòng một lần)
 *
 * Ai dùng: main.c (lúc khởi động), mô hình SystemC (dùng chung file này để có cùng ngưỡng detector).
 */
#include "config.h"

#include <stdio.h>
#include <stdlib.h> // strtod, strtol: đổi chữ thành số
#include <string.h> // memset, strcmp

#include "ini.h" // thư viện inih: ini_parse()

/*
 * config_defaults – điền giá trị mặc định cho mọi trường
 *
 * Input : c = struct cấu hình cần điền
 * Output: không có (kết quả nằm trong *c)
 * Ai gọi: main() và mô hình SystemC, ngay TRƯỚC config_load()
 *
 * Các giá trị ở đây trùng với dashcam.ini hiện tại, trừ 2 chỗ: brake_g (mặc định -0.45, file ini đặt -0.35)
 * và rotation (mặc định 0 nhờ memset, file ini đặt 180 vì camera gắn ngược).
 * Chúng chỉ có tác dụng khi file ini thiếu dòng đó hoặc không mở được file.
 */
void config_defaults(config_t *c)
{
    memset(c, 0, sizeof(*c)); // mọi trường về 0 trước (vd rotation = 0, demo_mode = 0, chuỗi rỗng)
    c->imu_bus = 1;
    c->imu_addr = 0x68;
    c->imu_range_g = 8;
    c->imu_dlpf = 3;
    detector_default_params(&c->det); // các ngưỡng detector: để detector.c tự điền (8 km/h, 150 ms, -0.45 g...)
    c->demo_crash_dv_kmh = 5.0;
    c->pre_s = 15;
    c->post_s = 15;
    c->width = 1920;
    c->height = 1080;
    c->fps = 30;
    c->bitrate = 8000000;
    c->segment_s = 60;
    // chuỗi không gán được bằng dấu = như số; phải chép vào mảng char. snprintf(đích, kích thước, "%s", nguồn)
    // chép an toàn: chuỗi dài hơn mảng thì bị cắt chứ không ghi tràn ra ngoài
    snprintf(c->camera_mode, sizeof c->camera_mode, "%s", "1640:1232");
    snprintf(c->data_dir, sizeof c->data_dir, "%s", "/home/pi/dashcam_data");
    c->min_free_percent = 15;
    snprintf(c->gps_device, sizeof c->gps_device, "%s", "/dev/serial0");
    c->gps_baud = 9600;
    c->gps_log = 1;
    c->web_port = 8000;
    snprintf(c->web_static, sizeof c->web_static, "%s", "web");
    snprintf(c->events_log, sizeof c->events_log, "%s", "/home/pi/dashcam_data/events.log");
}

// MACRO CÓ THAM SỐ: trước khi biên dịch, mỗi chỗ viết IS("imu", "bus") được thay bằng
//   (strcmp(section, "imu") == 0 && strcmp(name, "bus") == 0)
// tức là "dòng này thuộc mục [imu] VÀ tên khóa là bus". strcmp trả 0 khi 2 chuỗi giống nhau.
// Dùng macro chứ không dùng hàm vì nó dùng thẳng biến section, name của handler, viết cho gọn
#define IS(s, n) (strcmp(section, s) == 0 && strcmp(name, n) == 0)

/*
 * handler – xử lý MỘT dòng "tên = giá trị" của file ini (inih gọi hàm này cho từng dòng)
 *
 * Input : user    = con trỏ ta đưa cho ini_parse (ở đây là config_t *c). Kiểu void * = "con trỏ tới
 *                   bất cứ thứ gì": inih không biết config_t là gì, chỉ cầm hộ rồi trả lại
 *         section = tên mục, vd "imu" (không có dấu [ ])
 *         name    = tên khóa, vd "addr"
 *         value   = giá trị DẠNG CHỮ, vd "0x68" (đã bỏ ghi chú và dấu cách)
 * Output: 1 = dòng hợp lệ; 0 = giá trị sai (inih ghi nhớ số dòng lỗi đầu tiên, rồi vẫn đọc tiếp các dòng sau)
 * Ai gọi: ini_parse() trong config_load(), không gọi trực tiếp
 *
 * LƯU Ý: section, name, value chỉ còn đúng trong lúc handler đang chạy (inih dùng lại bộ nhớ đó cho dòng sau).
 * Vì vậy giá trị chữ phải CHÉP vào mảng của config_t (snprintf), không được cất con trỏ value.
 */
static int handler(void *user, const char *section, const char *name, const char *value)
{
    config_t *c = user; // đổi void * về đúng kiểu
    // đổi chữ thành số theo CẢ HAI cách, rồi tùy trường mà dùng v hay iv:
    //   strtod("0.150") -> 0.15 (số thực).   strtol(..., 0): cơ số 0 = tự nhận dạng: "0x68" -> 104 (hex),
    //   "9600" -> 9600. (Cẩn thận: số bắt đầu bằng 0 như "010" bị hiểu là hệ 8 = 8)
    //   NULL = không cần biết đọc tới đâu. Chữ không phải số (vd "x") thì ra 0
    double v = strtod(value, NULL);   /* số thực */
    long iv = strtol(value, NULL, 0); /* số nguyên, hiểu cả 0x68 */

    // chuỗi if / else if dài: so lần lượt, gặp khóa nào khớp thì gán vào trường đó.
    // (int)iv: ép long về int cho khớp kiểu trường
    if (IS("imu", "bus")) c->imu_bus = (int)iv;
    else if (IS("imu", "addr")) c->imu_addr = (int)iv;
    else if (IS("imu", "rate_hz")) c->det.rate_hz = v; // ghi ở mục [imu] nhưng là tham số của detector
    else if (IS("imu", "range_g")) c->imu_range_g = (int)iv;
    else if (IS("imu", "dlpf")) c->imu_dlpf = (int)iv;
    else if (IS("imu", "calib_s")) c->det.calib_s = v;
    else if (IS("detector", "crash_dv_kmh")) c->det.crash_dv_kmh = v;
    else if (IS("detector", "crash_window_ms")) c->det.crash_window_s = v / 1000.0; // file ghi ms, code dùng giây: 150 -> 0.150
    else if (IS("detector", "still_g")) c->det.still_g = v;
    else if (IS("detector", "gravity_tau_s")) c->det.gravity_tau_s = v;
    else if (IS("detector", "demo_crash_dv_kmh")) c->demo_crash_dv_kmh = v;
    else if (IS("detector", "brake_g")) c->det.brake_g = v;
    else if (IS("detector", "brake_min_ms")) c->det.brake_min_s = v / 1000.0; // ms -> giây
    else if (IS("detector", "lpf_alpha")) c->det.lpf_alpha = v;
    else if (IS("detector", "cooldown_s")) c->det.cooldown_s = v;
    else if (IS("detector", "long_axis")) {
        int a = detector_axis_from_name(value); // "x" -> 0, "y" -> 1, "z" -> 2, khác -> -1
        if (a < 0) { fprintf(stderr, "config: long_axis phải là x, y hoặc z\n"); return 0; } // giá trị sai: giữ mặc định, báo lỗi
        c->det.long_axis = a;
    }
    else if (IS("detector", "long_sign")) c->det.long_sign = iv < 0 ? -1 : 1; // số âm -> -1, còn lại -> +1
    else if (IS("clip", "pre_s")) c->pre_s = v;
    else if (IS("clip", "post_s")) c->post_s = v;
    else if (IS("recording", "width")) c->width = (int)iv;
    else if (IS("recording", "height")) c->height = (int)iv;
    else if (IS("recording", "fps")) c->fps = (int)iv;
    else if (IS("recording", "bitrate")) c->bitrate = (int)iv;
    else if (IS("recording", "segment_s")) c->segment_s = (int)iv;
    else if (IS("recording", "data_dir")) snprintf(c->data_dir, sizeof c->data_dir, "%s", value); // chuỗi: chép vào mảng
    else if (IS("recording", "demo_mode")) c->demo_mode = (int)iv;
    else if (IS("recording", "rotation")) {
        // chỉ nhận 0 hoặc 180 (camera chỉ lật được nửa vòng trong ISP)
        if (iv != 0 && iv != 180) { fprintf(stderr, "config: rotation phải là 0 hoặc 180\n"); return 0; }
        c->rotation = (int)iv;
    }
    else if (IS("recording", "camera_mode")) snprintf(c->camera_mode, sizeof c->camera_mode, "%s", value);
    else if (IS("storage", "min_free_percent")) c->min_free_percent = (int)iv;
    else if (IS("gps", "device")) snprintf(c->gps_device, sizeof c->gps_device, "%s", value);
    else if (IS("gps", "baud")) c->gps_baud = (int)iv;
    else if (IS("gps", "log")) c->gps_log = (int)iv;
    else if (IS("web", "port")) c->web_port = (int)iv;
    else if (IS("web", "static_dir")) snprintf(c->web_static, sizeof c->web_static, "%s", value);
    else if (IS("log", "events_log")) snprintf(c->events_log, sizeof c->events_log, "%s", value);
    // không khớp khóa nào (gõ sai tên, hoặc khóa cũ không còn dùng): chỉ in cảnh báo, vẫn trả 1 (không coi là lỗi)
    else fprintf(stderr, "config: bỏ qua khóa lạ [%s] %s\n", section, name);
    return 1;
}

/*
 * config_load – đọc file ini, ghi đè lên các giá trị đang có trong *c
 *
 * Input : c    = cấu hình (đã config_defaults)
 *         path = đường dẫn file ini, vd "config/dashcam.ini"
 * Output: 0 = đọc trơn tru;  -1 = không mở được file (dùng toàn bộ mặc định);
 *         số dương = số thứ tự dòng ĐẦU TIÊN bị lỗi (dòng đó giữ mặc định, các dòng đúng khác vẫn được dùng).
 *         main.c in "(dùng giá trị mặc định)" cho mọi trường hợp khác 0 – với số dương thì câu này chỉ đúng cho dòng lỗi
 * Ai gọi: main(), mô hình SystemC (lỗi thì SystemC dừng luôn)
 */
int config_load(config_t *c, const char *path)
{
    // ini_parse(file, hàm xử lý từng dòng, con trỏ đưa kèm cho hàm đó).
    // Truyền TÊN HÀM handler như một tham số (con trỏ hàm), giống status_json trong main.c
    int r = ini_parse(path, handler, c);
    // demo_mode đọc xong mới biết, nên áp dụng SAU khi đọc hết file:
    // ghi đè segment_s và ngưỡng va chạm, bất kể file ghi gì cho 2 khóa đó
    if (c->demo_mode) { /* chế độ demo: đoạn ngắn, ngưỡng va chạm thấp */
        c->segment_s = 10;                          // mỗi file loop/ 10 s (để demo nhanh thấy file mới)
        c->det.crash_dv_kmh = c->demo_crash_dv_kmh; // 5 km/h thay vì 8
    }
    if (r == -1) fprintf(stderr, "config: không mở được %s\n", path);
    else if (r > 0) fprintf(stderr, "config: lỗi ở dòng %d của %s\n", r, path);
    return r;
}

/*
 * config_print – in cài đặt IMU và detector ra màn hình lúc khởi động (để chắc file ini được đọc đúng)
 *
 * Input : c = cấu hình đã đọc.  Output: không có
 * Ai gọi: main(), ngay sau config_load()
 *
 * Vd: "imu: bus=1 addr=0x68 rate=100 Hz range=±8 g dlpf=3 calib=2.0 s"
 *     "detector: crash ΔV>=8.0 km/h in 150 ms, brake<-0.35 g for >=300 ms, ... axis=x sign=+1"
 */
void config_print(const config_t *c)
{
    const detector_params_t *d = &c->det; // tên ngắn cho các tham số detector
    // %02x: số nguyên in dạng hex, ít nhất 2 chữ số (0x68)
    printf("imu: bus=%d addr=0x%02x rate=%.0f Hz range=±%d g dlpf=%d calib=%.1f s\n",
           c->imu_bus, c->imu_addr, d->rate_hz, c->imu_range_g, c->imu_dlpf, d->calib_s);
    // x 1000: in lại ra ms cho giống file ini.
    // "xyz"[d->long_axis]: lấy ký tự thứ long_axis của chuỗi "xyz" (0 -> 'x', 1 -> 'y'), in bằng %c (1 ký tự).
    // %+d: in số nguyên luôn kèm dấu (+1 / -1). %s cuối: thêm chữ "[DEMO]" nếu đang ở chế độ demo, không thì chuỗi rỗng
    printf("detector: crash ΔV>=%.1f km/h in %.0f ms, brake<%.2f g for >=%.0f ms, alpha=%.2f, cooldown=%.1f s,"
           " gravity tau=%.1f s, axis=%c sign=%+d%s\n",
           d->crash_dv_kmh, d->crash_window_s * 1000, d->brake_g,
           d->brake_min_s * 1000, d->lpf_alpha, d->cooldown_s, d->gravity_tau_s, "xyz"[d->long_axis], d->long_sign,
           c->demo_mode ? "  [DEMO]" : "");
}
