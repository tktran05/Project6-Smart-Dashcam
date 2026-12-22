/* timeutil.c – code của các hàm thời gian / nhiệt độ / CPU khai báo trong timeutil.h
 *
 * Xem phần "HAI LOẠI ĐỒNG HỒ" ở timeutil.h trước: giờ mono để đo và chờ, giờ thực để hiển thị.
 *
 * KIỂU DỮ LIỆU THỜI GIAN CỦA LINUX:
 *   struct timespec { time_t tv_sec; long tv_nsec; }   giờ = tv_sec giây + tv_nsec nano giây
 *       (1 nano giây = 1 phần tỉ giây; tv_nsec luôn từ 0 đến 999 999 999). Vd 12.5 s = {12, 500000000}
 *       Hàm hệ thống dùng kiểu này cho chính xác, nhưng tính toán thì khó. Nên trong code này
 *       giờ mono được đổi thành 1 số double (giây có phần thập phân), cần thì đổi ngược lại.
 *   time_t     số giây tính từ 1970-01-01 00:00 giờ quốc tế (UTC) – giờ thực dạng 1 con số
 *   struct tm  giờ thực tách ra từng phần: năm, tháng, ngày, giờ, phút, giây (để in ra chữ)
 *
 * NGUỒN DỮ LIỆU TỪ HỆ THỐNG: Linux đưa thông tin phần cứng ra dưới dạng các FILE CHỮ ảo trong /sys và /proc.
 * Đọc nhiệt độ hay % CPU = mở file đó, đọc 1 dòng, đổi chữ thành số (hàm read_line bên dưới).
 */
#include "timeutil.h"

#include <stdio.h>
#include <stdlib.h>    // atoi: chuỗi -> số nguyên
#include <string.h>
#include <sys/timex.h> // adjtimex, STA_UNSYNC: hỏi trạng thái đồng hồ của hệ điều hành

/*
 * mono_now – giờ mono hiện tại, tính bằng giây (số thực)
 *
 * Input : không có
 * Output: số giây từ lúc Pi khởi động, vd 1234.567891. Chỉ có ý nghĩa khi đem trừ cho nhau:
 *         double t0 = mono_now(); ... ; double da_qua = mono_now() - t0;
 * Ai gọi: rất nhiều nơi (mốc khung hình, mẫu IMU, bản ghi GPS, đo thời gian chờ)
 */
double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts); // hệ điều hành điền giờ mono vào ts
    return ts.tv_sec + ts.tv_nsec * 1e-9; // gộp thành 1 số: giây + nano giây x 10^-9. Vd {1234, 567000000} -> 1234.567
}

/*
 * mono_timespec – đổi mốc giờ mono dạng double sang struct timespec (ngược với mono_now)
 *
 * Input : t = mốc giờ mono (giây), thường là mono_now() + số giây muốn chờ
 * Output: struct timespec tương ứng, vd 1234.5 -> {1234, 500000000}. Hàm trả về cả struct (C cho phép)
 * Ai gọi: mono_sleep_until() bên dưới; eventclip.c, ringbuf.c (hạn chờ cho pthread_cond_timedwait)
 */
struct timespec mono_timespec(double t)
{
    struct timespec ts;
    ts.tv_sec = (time_t)t; // ép sang số nguyên = bỏ phần thập phân: 1234.5 -> 1234
    ts.tv_nsec = (long)((t - (double)ts.tv_sec) * 1e9); // phần thập phân x 10^9 = nano giây: 0.5 -> 500000000
    // phép nhân số thực có thể làm tròn 0.9999999999 thành đúng 1 000 000 000, mà tv_nsec phải < 10^9:
    // khi đó cộng 1 vào giây, trừ 10^9 khỏi nano giây
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; } /* do làm tròn */ // L = hằng số kiểu long
    return ts;
}

/*
 * mono_sleep_until – ngủ tới đúng mốc giờ mono t (mốc TUYỆT ĐỐI, không phải "ngủ bao lâu")
 *
 * Input : t = mốc cần thức dậy (giờ mono, giây). Mốc đã qua thì trả về ngay
 * Output: không có
 * Ai gọi: sample_loop() trong imu.c, để các mẫu cách nhau đúng 10 ms (giải thích ở imu.c)
 */
void mono_sleep_until(double t)
{
    struct timespec ts = mono_timespec(t);
    // clock_nanosleep(đồng hồ, cờ, mốc, NULL): TIMER_ABSTIME = ts là mốc tuyệt đối, ngủ tới khi đồng hồ chạm mốc.
    // Hàm trả 0 khi ngủ đủ; trả khác 0 (EINTR) nếu bị một tín hiệu (vd Ctrl+C) đánh thức giữa chừng.
    // Khi đó cứ gọi lại với cùng mốc: vì là mốc tuyệt đối nên không bị ngủ thừa.
    // Vòng while có thân rỗng { }: mọi việc nằm trong điều kiện
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) != 0) { /* EINTR: ngủ tiếp */ }
}

/*
 * sleep_ms – ngủ một khoảng ms mili giây (khoảng TƯƠNG ĐỐI, tính từ bây giờ)
 *
 * Input : ms = số mili giây, vd 500 = nửa giây
 * Output: không có
 * Ai gọi: nhiều vòng lặp cần nghỉ (gps.c, imu.c, main.c, recorder.c, storage.c, proc.c)
 *
 * Khác mono_sleep_until: bị tín hiệu đánh thức thì về sớm luôn, không ngủ tiếp. Chấp nhận được vì
 * các chỗ dùng sleep_ms không cần chính xác (chỉ để vòng lặp khỏi chạy liên tục, tốn CPU).
 */
void sleep_ms(int ms)
{
    // điền struct theo thứ tự trường {tv_sec, tv_nsec}. Vd ms = 1500:
    //   1500 / 1000 = 1 giây (chia số nguyên bỏ phần dư);  (1500 % 1000) x 10^6 = 500 x 10^6 nano giây
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL); // ngủ đúng khoảng ts; NULL = không cần biết còn lại bao lâu nếu bị đánh thức sớm
}

/*
 * cond_init_mono – khởi tạo một biến điều kiện (pthread_cond_t) dùng giờ mono cho hạn chờ
 *
 * Input : cond = biến điều kiện cần khởi tạo
 * Output: không có
 * Ai gọi: eventclip.c (chờ sự kiện từ IMU), ringbuf.c (chờ khung hình mới)
 *
 * BIẾN ĐIỀU KIỆN là gì: cách để một thread NGỦ CHỜ tới khi thread khác báo "có việc rồi"
 * (pthread_cond_signal), thay vì cứ vài ms lại kiểm tra một lần. pthread_cond_timedwait cho chờ có hạn:
 * hết hạn mà chưa ai báo thì cũng thức dậy.
 * VẤN ĐỀ: mặc định hạn chờ tính bằng giờ THỰC. Nếu giờ thực nhảy (Pi vừa lấy được giờ từ Internet)
 * thì thread có thể ngủ quá lâu hoặc thức ngay. Hàm này đổi sang giờ MONO, nên hạn chờ tạo bằng
 * mono_timespec(mono_now() + 0.5) luôn đúng 0.5 s.
 */
void cond_init_mono(pthread_cond_t *cond)
{
    pthread_condattr_t a; // "bộ cài đặt" cho biến điều kiện
    pthread_condattr_init(&a); // tạo bộ cài đặt với giá trị mặc định
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC); // đổi đồng hồ dùng cho hạn chờ sang giờ mono
    pthread_cond_init(cond, &a); // tạo biến điều kiện theo bộ cài đặt đó
    pthread_condattr_destroy(&a); // bộ cài đặt dùng xong thì hủy; biến điều kiện đã tạo vẫn giữ cài đặt
}

/*
 * real_time_str – lấy giờ thực hiện tại (giờ Việt Nam theo cài đặt của Pi), in ra chữ theo mẫu fmt
 *
 * Input : buf = mảng char nhận kết quả
 *         n   = kích thước buf (để không ghi tràn)
 *         fmt = mẫu định dạng của strftime: %Y năm, %m tháng, %d ngày, %H giờ, %M phút, %S giây
 *               vd "%Y-%m-%d %H:%M:%S" -> "2026-12-21 14:30:05";  "%Y%m%d_%H%M%S" -> "20261221_143005"
 * Output: không có (kết quả nằm trong buf)
 * Ai gọi: main.c write_osd() (chữ trên video), gps.c run() (tên file nhật ký NMEA)
 */
void real_time_str(char *buf, size_t n, const char *fmt)
{
    time_t now = time(NULL); // giờ thực dạng số giây từ 1970 (giờ quốc tế UTC)
    struct tm tm;
    // tách số giây thành năm / tháng / ngày / giờ..., theo múi giờ cài trên Pi (UTC+7).
    // Dùng localtime_r chứ không dùng localtime: bản không có _r dùng chung 1 vùng nhớ cho mọi thread,
    // thread GPS và thread main gọi cùng lúc sẽ ghi đè kết quả của nhau. Bản _r ghi vào biến tm riêng
    localtime_r(&now, &tm);
    strftime(buf, n, fmt, &tm); // điền buf theo mẫu fmt (giống printf nhưng cho ngày giờ)
}

/*
 * real_time_ms_str – giờ thực hiện tại đến mili giây, dạng "2026-12-21 14:30:05.123"
 *
 * Input : buf, n = mảng nhận kết quả và kích thước của nó (cần ít nhất 24 byte)
 * Output: không có (kết quả nằm trong buf)
 * Ai gọi: main.c status_json() (giờ trên trang web), eventclip.c (mỗi dòng trong events.log)
 */
void real_time_ms_str(char *buf, size_t n)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts); // như time(NULL) nhưng có thêm nano giây
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm); // phần giây -> năm / tháng / ngày / giờ... (giống hàm trên)
    char tmp[32];
    strftime(tmp, sizeof tmp, "%Y-%m-%d %H:%M:%S", &tm);
    // nối thêm phần mili giây: nano giây / 10^6. %03ld = số long, rộng 3 chữ số, thiếu thì thêm 0 phía trước:
    // 5 ms -> ".005", 123 ms -> ".123"
    snprintf(buf, n, "%s.%03ld", tmp, ts.tv_nsec / 1000000L);
}

/*
 * clock_synced – giờ thực đã được đồng bộ qua Internet (NTP) chưa
 *
 * Input : không có
 * Output: 1 = đã đồng bộ (giờ đáng tin), 0 = chưa
 * Ai gọi: main.c status_json() -> trang web hiện "clock_synced"
 *
 * LƯU Ý: chỉ khi có Internet (NTP) mới thành 1. Không có mạng thì giờ vẫn có thể đúng nhờ chip RTC
 * DS3231, nhưng hàm này vẫn trả 0, vì hệ điều hành chỉ coi là "đã đồng bộ" khi NTP chỉnh đồng hồ.
 */
int clock_synced(void)
{
    struct timex tx = {0}; // xóa về 0: modes = 0 nghĩa là chỉ HỎI trạng thái, không chỉnh gì
    // adjtimex trả TIME_ERROR khi đồng hồ chưa đồng bộ. tx.status là các cờ bit; & STA_UNSYNC lấy ra
    // bit "chưa đồng bộ". Đồng bộ = không lỗi VÀ bit đó bằng 0
    return adjtimex(&tx) != TIME_ERROR && !(tx.status & STA_UNSYNC);
}

/*
 * read_line – đọc dòng đầu tiên của một file chữ nhỏ (bỏ ký tự xuống dòng ở cuối)
 *
 * Input : path = đường dẫn file, vd "/proc/stat"
 *         buf  = mảng nhận dòng chữ;  n = kích thước buf
 * Output: 0 = đọc được (dòng nằm trong buf), -1 = không mở được file hoặc file rỗng
 * Ai gọi: soc_temperature, cpu_percent (chỉ trong file này, vì "static")
 */
static int read_line(const char *path, char *buf, size_t n)
{
    FILE *f = fopen(path, "r"); // "r" = mở để đọc
    if (!f) return -1; // không có file (vd chạy trên máy không phải Pi)
    if (!fgets(buf, (int)n, f)) { fclose(f); return -1; } // fgets đọc 1 dòng (kể cả \n); NULL = không đọc được gì
    fclose(f);
    // strcspn(buf, "\n") = vị trí của \n đầu tiên (không có thì là độ dài chuỗi). Đặt 0 ở đó = cắt chuỗi tại \n
    buf[strcspn(buf, "\n")] = 0;
    return 0;
}

/*
 * soc_temperature – đọc nhiệt độ chip xử lý (SoC) của Pi
 *
 * Input : celsius = địa chỉ biến nhận kết quả (°C)
 * Output: 0 = đọc được, -1 = không đọc được (không đụng tới *celsius)
 * Ai gọi: main.c status_json() -> trang web "cpu_temp_c". Pi 4 tự giảm tốc khi nóng quá khoảng 80 °C
 *
 * thermal_zone0 trên Pi luôn là cảm biến của SoC; file chứa 1 số, đơn vị mili độ C, vd "48920" = 48.92 °C.
 */
int soc_temperature(double *celsius)
{
    char val[32];
    if (read_line("/sys/class/thermal/thermal_zone0/temp", val, sizeof val)) return -1;
    *celsius = atoi(val) / 1000.0; // chia 1000.0 (số thực) để giữ phần thập phân; chia 1000 (số nguyên) sẽ mất
    return 0;
}

/* /proc/stat: "cpu user nice system idle iowait irq softirq steal" (cộng dồn từ lúc bật máy, gộp mọi nhân) */
/*
 * cpu_percent – % thời gian CPU bận, tính từ lần gọi trước tới bây giờ
 *
 * Input : không có
 * Output: 0–100 (%). 100 = cả 4 nhân bận hết. Lần gọi đầu tiên chỉ lấy mốc, kết quả không có ý nghĩa.
 *         Lỗi thì trả 0
 * Ai gọi: main(): gọi 1 lần lúc khởi động để lấy mốc, sau đó mỗi 5 s -> app.cpu -> trang web
 *
 * CÁCH TÍNH: dòng đầu /proc/stat là các bộ đếm "đã dành bao nhiêu thời gian cho việc gì" (đơn vị 1/100 s,
 * cộng dồn từ lúc bật máy, gộp cả 4 nhân), vd "cpu  4705 0 1300 95000 200 0 30 0".
 * Một con số cộng dồn không nói được gì; phải lấy HIỆU giữa 2 lần đọc:
 *   dt = tổng tăng thêm,  di = phần rảnh (idle + iowait) tăng thêm
 *   % bận = (dt - di) / dt x 100.   Vd 5 s x 4 nhân = 2000 đơn vị, trong đó rảnh 1500 -> 25 %
 */
double cpu_percent(void)
{
    // "static" ĐẶT TRONG HÀM: biến không mất đi khi hàm kết thúc, giữ giá trị tới lần gọi sau
    // (biến thường thì tạo mới mỗi lần gọi). Lần đầu bằng 0. Đây là chỗ nhớ "lần đọc trước".
    // Vì chỉ có 1 bản dùng chung nên chỉ được gọi từ 1 thread (main), như ghi ở timeutil.h
    static unsigned long long last_total, last_idle;
    char line[256];
    unsigned long long v[8] = {0}, total = 0; // unsigned long long = số nguyên không âm 64 bit (bộ đếm rất lớn)
    if (read_line("/proc/stat", line, sizeof line)) return 0;
    // sscanf: đọc số từ chuỗi theo mẫu (ngược với printf). %llu = 1 số unsigned long long.
    // Dấu cách trong mẫu khớp với bao nhiêu dấu cách cũng được ("cpu  4705" có 2 dấu cách vẫn khớp).
    // &v[0] = địa chỉ ô v[0], để sscanf ghi số vào đó. Trả về số lượng số đọc được;
    // cần ít nhất 5 (tới iowait) mới tính được
    if (sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
               &v[6], &v[7]) < 5) return 0;
    for (int i = 0; i < 8; i++) total += v[i]; // tổng mọi loại thời gian
    // idle = v[3] (rảnh) + v[4] (rảnh vì chờ đọc / ghi thẻ nhớ). dt, di = phần tăng thêm từ lần trước
    unsigned long long idle = v[3] + v[4], dt = total - last_total, di = idle - last_idle;
    last_total = total; // lưu lại cho lần gọi sau
    last_idle = idle;
    // chỉ chia khi hợp lệ: dt > 0 (tránh chia cho 0 nếu gọi 2 lần quá sát) và di <= dt
    // (tránh số âm). (double) đổi sang số thực trước khi chia, nếu không chia số nguyên sẽ mất phần lẻ
    return dt > 0 && di <= dt ? 100.0 * (double)(dt - di) / (double)dt : 0;
}
