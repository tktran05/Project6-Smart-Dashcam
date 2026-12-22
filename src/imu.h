/*
 * imu.h – "bảng giới thiệu" của phần IMU: MPU-6050 qua I²C (/dev/i2c-N) + luồng 100 Hz chạy bộ phát hiện sự kiện.
 *         Chỉ khai báo, code thật nằm ở imu.c.
 * 
 * =====TÓM TẮT====================================================================
 * imu.c mở chip I²C, cài ±8 g / 100 Hz, rồi cứ đúng 10 ms đọc 6 byte, 
 * đổi ra g và đưa cho detector. Có sự kiện thì báo eventclip. 
 * Chip hỏng thì tự thử lại, và video không bị ảnh hưởng.
 * =====TÓM TẮT====================================================================
 * 
 * Luồng IMU: clock_nanosleep đúng nhịp 100 Hz -> đọc gia tốc -> detector_update()
 *            -> có sự kiện thì eventclip_trigger().
 *   (clock_nanosleep nằm trong mono_sleep_until() của timeutil.c: ngủ tới một mốc giờ tuyệt đối,
 *    nhờ vậy các mẫu cách nhau đúng 10 ms, không bị trôi)
 * IMU hỏng giữa chừng: ok = 0 (web báo "Không có"), thử mở lại mỗi 5 s.
 *   (hỏng = đọc lỗi liên tiếp 1 s, vd lỏng dây. Video vẫn ghi bình thường, chỉ không có clip sự kiện)
 *
 * AI DÙNG FILE NÀY?
 *   imu.c   : viết code cho 2 hàm bên dưới, đặt ok
 *   main.c  : có biến app.imu (kiểu imu_task_t)
 *               main()        gọi imu_task_start() lúc khởi động, imu_task_stop() lúc tắt
 *               status_json() đọc app.imu.ok -> trang web hiện IMU có / không
 *
 * Cùng kiểu với gps.h: một struct "task" gói mọi thứ + 2 hàm bật / tắt. Khác ở chỗ IMU không giữ
 * "kết quả mới nhất" cho người khác đọc: có sự kiện thì nó chủ động gọi sang eventclip.
 */

// include guard: lần include thứ 2 trong cùng một file .c thì IMU_H đã có -> bỏ qua cả khối tới #endif
#ifndef IMU_H
#define IMU_H

#include <pthread.h> // cần kiểu pthread_t (định danh thread) cho trường th

#include "config.h"    // cần kiểu config_t (các cài đặt đọc từ config/dashcam.ini)
#include "eventclip.h" // cần kiểu eventclip_t (phần cắt clip, nơi nhận sự kiện).
                       // eventclip.h lại include detector.h, nên imu.c dùng được detector_t, event_t mà không cần include thêm

/*
 * imu_task_t – mọi thứ của phần IMU gói vào 1 struct ("task" = công việc chạy nền).
 *
 * main.c tạo 1 biến (app.imu), đưa địa chỉ &app.imu cho imu_task_start() / imu_task_stop().
 * imu_task_start() đưa đúng địa chỉ này cho thread mới (hàm run() trong imu.c), nên thread IMU và main
 * cùng nhìn vào một vùng nhớ: thread đặt ok; main đặt stop, web đọc ok.
 *
 * Cách viết typedef struct { ... } imu_task_t; giải thích ở gps.h (đặt tên cho một kiểu struct).
 */
typedef struct {
    const config_t *cfg; // địa chỉ cấu hình (&app.cfg). run() lấy imu_bus, imu_addr, imu_range_g, imu_dlpf
                         // (mục [imu]) và det (các ngưỡng phát hiện, mục [detector]).
    eventclip_t *ec;     // địa chỉ phần cắt clip (&app.ec). Có sự kiện thì imu.c gọi eventclip_trigger(t->ec, ...)
    pthread_t th;        // định danh thread IMU: pthread_create() điền vào, pthread_join() dùng để chờ nó kết thúc
    volatile int stop, ok;
    // stop: cờ dừng. imu_task_stop() (thread main) đặt = 1 -> vòng lặp trong run() / sample_loop() thấy và thoát.
    // ok  : cờ IMU đang hoạt động. 1 = chip mở được và đang đọc 100 Hz; 0 = không có chip, hoặc đang chờ mở lại.
    //       status_json() gửi lên web thành "imu": true/false.
    // volatile: báo trình biên dịch "biến này có thể bị thread khác đổi bất cứ lúc nào", nên mỗi lần dùng
    //       phải đọc lại từ bộ nhớ. Không có volatile, vòng while(!t->stop) có thể không bao giờ thấy stop đổi.
} imu_task_t;

/*
 * Hai hàm duy nhất file khác được gọi (code ở cuối imu.c). Ở đây chỉ có nguyên mẫu (prototype):
 * tên, kiểu trả về, kiểu tham số, kết thúc bằng dấu ; thay vì { ... }.
 */

// imu_task_start – bật phần IMU: điền t rồi tạo thread chạy run() (thread này mở chip và đọc 100 Hz mãi)
//   Input : t   = địa chỉ struct của phần IMU (&app.imu)
//           cfg = cấu hình (&app.cfg)
//           ec  = phần cắt clip (&app.ec), nơi nhận sự kiện
//   Output: 0 = tạo thread được, khác 0 = lỗi. Có chip hay không thì xem t->ok, không báo ở đây
//   Ai gọi: main(), lúc khởi động
int imu_task_start(imu_task_t *t, const config_t *cfg, eventclip_t *ec);

// imu_task_stop – tắt phần IMU: đặt t->stop = 1 rồi chờ thread IMU thoát hẳn (khoảng 0.1–0.2 s)
//   Input : t = struct đã dùng khi gọi imu_task_start().  Output: không có
//   Ai gọi: main(), lúc tắt chương trình (sau Ctrl+C)
void imu_task_stop(imu_task_t *t);

#endif // hết khối include guard (mở ở #ifndef IMU_H)
