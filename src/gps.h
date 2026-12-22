/*
 * gps.h – "bảng giới thiệu" của phần GPS: cho file khác biết phần GPS có những gì, KHÔNG chứa code chạy.
 *         Code thật nằm ở gps.c (đọc GPS NEO-6M / NEO-M8N qua UART, câu chữ chuẩn NMEA 0183).
 *
 * FILE .h ĐỂ LÀM GÌ?
 *   main.c muốn bật GPS và đọc tọa độ, nhưng không cần biết gps.c làm thế nào. Nó chỉ cần biết:
 *     - hình dạng các struct (gồm những trường nào)  -> gps_fix_t, gps_task_t
 *     - tên + tham số các hàm được phép gọi            -> gps_task_start, gps_task_stop
 *   Những thứ đó ghi ở đây. main.c viết #include "gps.h" thì trình biên dịch chép nguyên file này vào chỗ đó.
 *   Các hàm static trong gps.c (nmea_parse, gps_read_line...) không ghi ở đây -> file khác không gọi được.
 *
 * AI DÙNG FILE NÀY?
 *   gps.c   : viết code cho 2 hàm bên dưới, ghi kết quả vào fix, đặt ok
 *   main.c  : có biến app.gps (kiểu gps_task_t)
 *               main()        gọi gps_task_start() lúc khởi động, gps_task_stop() lúc tắt
 *               write_osd()   đọc app.gps.fix mỗi giây     -> dòng chữ in lên video
 *               status_json() đọc app.gps.fix và app.gps.ok -> thẻ GPS trên trang web (web gọi mỗi 3 s)
 *               vòng lặp main in fix ra màn hình mỗi 5 s ("[trạng thái] ... GPS FIX 8 vệ tinh ...")
 *
 * CÁCH gps.c ĐỌC GPS (tóm tắt, chi tiết xem comment trong gps.c):
 *   - termios: cài cổng UART 9600 bit/s, 8N1 (8 bit dữ liệu, không bit chẵn lẻ, 1 bit stop), chế độ thô
 *     (byte nhận được giữ nguyên, hệ điều hành không xử lý gì). Đọc theo dòng, mỗi dòng kết thúc bằng \n.
 *   - Checksum: XOR mọi ký tự giữa '$' và '*', so với 2 chữ số hex sau '*'. Lệch -> câu hỏng, bỏ.
 *   - Chấp nhận mọi "talker" (2 chữ sau '$', cho biết hệ vệ tinh nào): $GP (GPS của Mỹ, NEO-6M gửi loại này),
 *     $GN (trộn nhiều hệ, NEO-M8N), $GL (GLONASS), $GA (Galileo), $BD (BeiDou). gps.c bỏ 3 ký tự đầu
 *     rồi chỉ xem 3 chữ sau là "RMC" hay "GGA".
 *   - RMC: trạng thái A (có định vị) / V (chưa), vĩ độ, kinh độ, tốc độ (knot -> km/h: x 1.852).
 *   - GGA: số vệ tinh.
 *   - Tọa độ NMEA ddmm.mmmm (vĩ độ) / dddmm.mmmm (kinh độ) -> độ thập phân = dd + mm.mmmm/60; S/W -> âm.
 *     Ví dụ "2100.3060",N -> 21 + 0.3060/60 = 21.0051
 *
 * THREAD GPS GHI SỔ NHẬT KÝ (telemetry) THẾ NÀO:
 *   - mỗi câu RMC (module gửi 1 câu mỗi giây) -> 1 bản ghi; có định vị thì ghi tọa độ,
 *     câu RMC trạng thái V thì ghi "chưa có vị trí".
 *   - mất GPS hẳn (không có câu RMC nào) vẫn ghi "chưa có vị trí", khoảng 1.5–2 s một lần,
 *     để file GPX của clip không bị trống một đoạn mà không rõ lý do.
 */

// "include guard": nếu một file .c lỡ include gps.h 2 lần (ví dụ include trực tiếp, và include qua
// một file .h khác), lần 2 GPS_H đã được define -> bỏ qua cả khối tới #endif, tránh lỗi "khai báo trùng".
#ifndef GPS_H // nếu chưa có tên GPS_H ...
#define GPS_H // ... thì tạo nó, rồi đọc phần dưới

#include <pthread.h> // cần kiểu pthread_t (định danh thread) cho trường th

#include "config.h"    // cần kiểu config_t (các cài đặt đọc từ config/dashcam.ini)
#include "telemetry.h" // cần kiểu telemetry_t (sổ nhật ký GPS 10 phút)

/*
 * gps_fix_t – kết quả GPS mới nhất ("fix" = lần định vị). Chỉ có 1 bản duy nhất, có tin mới là ghi đè.
 *
 * Cách viết: typedef struct { ... } gps_fix_t;
 *   struct { ... } = gói nhiều biến vào một khối. typedef đặt tên cho khối đó là gps_fix_t,
 *   từ đó viết "gps_fix_t x;" như int, double (không cần viết "struct" đằng trước).
 *
 * Ai ghi : nmea_parse() trong gps.c (câu RMC ghi valid/lat/lon/speed_kmh, câu GGA ghi sats);
 *          run() trong gps.c xóa valid, sats, speed_kmh về 0 nếu quá 3 s không có câu RMC.
 * Ai đọc : main.c write_osd() và status_json(), qua biến app.gps.fix.
 *
 * LƯU Ý khi dùng:
 *   - Luôn xem valid trước. valid = 0 thì lat, lon KHÔNG bị xóa, vẫn là vị trí cũ lần cuối có định vị
 *     (lúc mới chạy là 0, 0). write_osd() làm đúng: valid = 0 thì in "GPS: no fix".
 *   - Thread GPS ghi, thread main và thread web đọc cùng lúc mà không khóa (mutex). Có thể đọc phải
 *     lúc đang ghi dở (lat mới, lon cũ), lệch tối đa 1 giây -> chấp nhận được vì chỉ để hiển thị.
 *     Bản ghi cho file GPX thì đi đường khác (sổ telemetry, có khóa), nên không bị lỗi này.
 */
typedef struct {
    int valid;          /* 1 = đang có định vị (câu RMC trạng thái A và có đủ tọa độ), 0 = chưa có / mất */
    double lat, lon;    /* vĩ độ, kinh độ, độ thập phân. Bắc và đông là số dương, nam và tây là số âm.
                           "double lat, lon;" = khai báo 2 biến cùng kiểu double trên một dòng */
    double speed_kmh;   /* tốc độ (km/h), do chính module GPS tính ra, không phải tính từ 2 vị trí liên tiếp.
                           Cách module tính: vệ tinh đang bay, xe đang chạy nên tần số tín hiệu thu được lệch
                           đi một chút so với tần số phát (hiệu ứng Doppler). Đo độ lệch này từ nhiều vệ tinh
                           thì suy ra được vận tốc của xe. Câu RMC gửi đơn vị knot, gps.c nhân 1.852 ra km/h.
                           Mất định vị thì gps.c đặt về 0 */
    int sats;           /* số vệ tinh module đang dùng (lấy từ câu GGA). Có thể > 0 dù valid = 0:
                           đang bắt được vài vệ tinh nhưng chưa đủ để định vị (cần ít nhất 4) */
} gps_fix_t;

/*
 * gps_task_t – mọi thứ của phần GPS gói vào 1 struct ("task" = công việc chạy nền).
 *
 * main.c chỉ cần tạo 1 biến (app.gps), rồi đưa địa chỉ &app.gps cho gps_task_start() / gps_task_stop().
 * gps_task_start() lại đưa đúng địa chỉ này cho thread mới (hàm run() trong gps.c), nên thread GPS
 * và main cùng nhìn vào một vùng nhớ: thread ghi fix, ok; main đặt stop, đọc fix, ok.
 * Cùng kiểu với imu_task_t trong imu.h.
 */
typedef struct {
    const config_t *cfg; // địa chỉ cấu hình (&app.cfg); run() lấy gps_device, gps_baud, gps_log, data_dir.
                         // "const" = chỉ được đọc qua con trỏ này, không sửa được cấu hình
    telemetry_t *tel;    // địa chỉ sổ nhật ký (&app.tel) để run() thêm bản ghi. eventclip dùng chung cuốn sổ này
    pthread_t th;        // định danh thread GPS: pthread_create() điền vào, pthread_join() dùng để chờ nó kết thúc
    volatile int stop, ok;
    // stop: cờ dừng. gps_task_stop() (thread main) đặt = 1 -> vòng while trong run() thấy và thoát.
    // ok  : cờ GPS đang hoạt động. 1 = mở được cổng UART và đang đọc; 0 = không mở được, hoặc cổng lỗi giữa chừng.
    //       status_json() gửi lên web thành "gps": true/false.
    // volatile: báo trình biên dịch "biến này có thể bị thread khác đổi bất cứ lúc nào", nên mỗi lần dùng
    //       phải đọc lại từ bộ nhớ. Không có volatile, trình biên dịch có thể đọc stop 1 lần rồi giữ trong
    //       thanh ghi, vòng while(!t->stop) sẽ không bao giờ thấy stop đổi thành 1.
    gps_fix_t fix;       // kết quả mới nhất (struct ở trên). Nằm hẳn bên trong, không phải con trỏ:
                         // đọc bằng app.gps.fix.lat (main.c) hoặc t->fix.lat (gps.c)
} gps_task_t;

/*
 * Hai hàm duy nhất file khác được gọi (code ở cuối gps.c). Ở đây chỉ có "nguyên mẫu" (prototype):
 * tên, kiểu trả về, kiểu tham số, kết thúc bằng dấu ; thay vì { ... }.
 */

// gps_task_start – bật phần GPS: điền t rồi tạo thread chạy run() (thread này mở cổng và đọc GPS mãi)
//   Input : t   = địa chỉ struct của phần GPS (&app.gps)
//           cfg = cấu hình (&app.cfg)
//           tel = sổ nhật ký (&app.tel)
//   Output: 0 = tạo thread được, khác 0 = lỗi. Mở cổng GPS có được không thì xem t->ok, không báo ở đây
//   Ai gọi: main(), lúc khởi động
int gps_task_start(gps_task_t *t, const config_t *cfg, telemetry_t *tel);

// gps_task_stop – tắt phần GPS: đặt t->stop = 1 rồi chờ thread GPS thoát hẳn (tối đa khoảng 0.5 s)
//   Input : t = struct đã dùng khi gọi gps_task_start().  Output: không có
//   Ai gọi: main(), lúc tắt chương trình (sau Ctrl+C)
void gps_task_stop(gps_task_t *t);

#endif // hết khối include guard (mở ở #ifndef GPS_H)
