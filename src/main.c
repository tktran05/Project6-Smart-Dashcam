/*
 * dashcam – chương trình chính trên Pi (C11, pthread).
 *
 *   dashcam [-c config/dashcam.ini]
 *   (chạy: ./dashcam  hoặc  ./dashcam -c duong/dan/file.ini. Không ghi -c thì dùng config/dashcam.ini)
 *
 * Các luồng (mỗi module tự quản luồng của mình):
 *   recorder  : camera -> in chữ (OSD) -> H.264 phần cứng -> segment (loop/) + bộ đệm vòng 18 s trong RAM
 *   imu       : MPU-6050 100 Hz -> detector -> sự kiện -> eventclip
 *   gps       : NMEA qua UART -> telemetry 1 Hz
 *   eventclip : sự kiện -> clip 15 s trước + 15 s sau -> MP4 + GPX + JSON
 *   storage   : xoay vòng loop/ (mỗi 5 s)
 *   web       : clip browser cổng 8000
 *   main      : khởi động, ghi osd.txt mỗi giây, in trạng thái mỗi 5 s, dừng gọn khi Ctrl+C / SIGTERM / mất SSH
 *
 * FILE NÀY LÀM GÌ: là "người điều phối". Bản thân main.c không quay video hay đọc cảm biến; nó
 *   1. đọc cấu hình, tạo thư mục,
 *   2. bật từng module theo đúng thứ tự (mỗi module tự tạo thread của nó),
 *   3. vòng lặp chính: mỗi giây ghi dòng chữ cho video, mỗi 5 s in trạng thái ra màn hình,
 *   4. Ctrl+C thì tắt từng module theo thứ tự ngược lại, an toàn.
 *
 * CÁC MODULE NỐI VỚI NHAU QUA BIẾN app (mũi tên = "đưa địa chỉ cho"):
 *
 *   recorder --khung hình--> app.rb (bộ đệm vòng) --> eventclip --> events/evt_*.mp4 / .gpx / .json
 *   imu ------sự kiện------> app.ec (eventclip) ------^      ^
 *   gps ------bản ghi------> app.tel (sổ telemetry) ---------'
 *   gps ------app.gps.fix--> write_osd() -> osd.txt -> recorder in chữ lên video
 *   web ------gọi lại------> status_json() đọc mọi module -> trang web
 *   storage tự xóa segment cũ trong loop/ khi thẻ đầy
 *
 * Thread = một dòng chạy song song trong cùng chương trình. Chương trình này có 7 thread chạy cùng lúc
 * (main + 6 module), dùng chung vùng nhớ, nên đọc được biến của nhau.
 */
#include <signal.h>   // sigaction, SIGINT...: bắt tín hiệu Ctrl+C / tắt máy
#include <stdio.h>
#include <string.h>   // strcmp
#include <sys/stat.h> // mkdir
#include <time.h>     // time()

// header của từng module: cho biết struct và hàm bật / tắt của module đó
#include "config.h"
#include "eventclip.h"
#include "gps.h"
#include "imu.h"
#include "recorder.h"
#include "ringbuf.h"
#include "storage.h"
#include "telemetry.h"
#include "timeutil.h"
#include "web.h"

// ---- dừng chương trình bằng tín hiệu ----
// TÍN HIỆU (signal) là cách hệ điều hành "gõ cửa" chương trình: Ctrl+C gửi SIGINT, lệnh kill gửi SIGTERM,
// đóng cửa sổ SSH gửi SIGHUP. Mặc định chương trình bị giết ngay -> video đang ghi dở, clip đang xuất dở.
// Ở đây ta đăng ký hàm on_stop: khi có tín hiệu, hệ điều hành tạm ngắt main, gọi on_stop, rồi cho chạy tiếp.
// on_stop chỉ bật cờ g_stop = 1; vòng lặp chính thấy cờ thì đi tắt từng module cho gọn.
// (Trong hàm xử lý tín hiệu chỉ nên làm việc cực đơn giản như gán 1 biến, vì nó có thể chen vào bất cứ dòng nào)
//   static        : biến chỉ dùng trong file này
//   volatile      : mỗi lần dùng phải đọc lại từ bộ nhớ (on_stop đổi nó "sau lưng" vòng lặp)
//   sig_atomic_t  : kiểu số nguyên mà việc ghi diễn ra trọn vẹn trong 1 bước, không bị ngắt giữa chừng
static volatile sig_atomic_t g_stop = 0;
// s = số hiệu tín hiệu (không dùng). (void)s; chỉ để trình biên dịch khỏi cảnh báo "tham số không dùng"
static void on_stop(int s) { (void)s; g_stop = 1; }

/* toàn bộ trạng thái của chương trình */
// struct không tên, chỉ có đúng 1 biến là app. Đặt ở ngoài mọi hàm (biến toàn cục) để:
//   - status_json() (do thread web gọi) và write_osd() đọc được mọi module,
//   - biến rất lớn (bộ đệm, sổ 600 bản ghi...) không nằm trên stack của main mà ở vùng nhớ tĩnh,
//     và tự được đặt về 0 lúc chương trình bắt đầu.
// Mỗi module nhận địa chỉ phần của nó, vd &app.gps, &app.rb
static struct {
    config_t cfg;     // cấu hình đọc từ dashcam.ini
    ringbuf_t rb;     // bộ đệm vòng: ~18 s khung H.264 gần nhất trong RAM (recorder ghi, eventclip đọc)
    telemetry_t tel;  // sổ GPS 10 phút (gps ghi, eventclip đọc để làm GPX)
    recorder_t rec;   // phần quay video (camera, ffmpeg, segment loop/)
    eventclip_t ec;   // phần cắt clip sự kiện
    storage_t st;     // phần dọn thẻ nhớ
    imu_task_t imu;   // phần IMU + detector
    gps_task_t gps;   // phần GPS (app.gps.fix = vị trí mới nhất)
    web_t web;        // máy chủ web
    double fps, cpu; /* cập nhật mỗi 5 s */ // khung/giây và % CPU, vòng lặp chính tính, status_json gửi lên web
} app;

/* osd.txt: dòng chữ in lên mọi khung (ffmpeg drawtext đọc lại file này mỗi nửa giây).
   Ghi file tạm rồi đổi tên -> ffmpeg không bao giờ đọc phải file đang viết dở. */
/*
 * write_osd – viết dòng chữ "giờ | tốc độ | tọa độ | số vệ tinh" vào file osd.txt
 *
 * Input : path = đường dẫn osd.txt (data_dir/osd.txt)
 * Output: không có (kết quả là nội dung file). Lỗi mở file thì bỏ qua lượt này
 * Ai gọi: main(), 1 lần trước khi bật recorder và sau đó mỗi giây
 *
 * Nội dung, vd: "2026-12-21 14:30:05 |  45 km/h | 21.00510, 105.84290 | 8 sat"
 * recorder.c chạy ffmpeg với bộ lọc drawtext, đọc lại file này để in chữ lên từng khung trước khi nén.
 *
 * VÌ SAO GHI FILE TẠM RỒI ĐỔI TÊN: nếu ghi thẳng vào osd.txt, ffmpeg có thể đọc đúng lúc file mới viết
 * được một nửa (hoặc vừa bị xóa trắng) -> trên video nhấp nháy chữ cụt. rename() trên Linux thay file
 * trong MỘT bước: ai đọc cũng chỉ thấy file cũ đầy đủ hoặc file mới đầy đủ.
 */
static void write_osd(const char *path)
{
    char ts[32], line[160], tmp[320];
    real_time_str(ts, sizeof ts, "%Y-%m-%d %H:%M:%S"); // giờ thực, vd "2026-12-21 14:30:05"
    const gps_fix_t *g = &app.gps.fix; // con trỏ tới kết quả GPS mới nhất, cho đỡ viết app.gps.fix nhiều lần
    if (g->valid)
        // %3.0f: số thực, rộng 3 ký tự, 0 chữ số thập phân (45.3 -> " 45");
        // %.5f: 5 chữ số thập phân (≈ 1 m trên mặt đất); %d: số nguyên
        snprintf(line, sizeof line, "%s | %3.0f km/h | %.5f, %.5f | %d sat", ts, g->speed_kmh, g->lat, g->lon, g->sats);
    else
        snprintf(line, sizeof line, "%s | GPS: no fix", ts); // không có định vị: chỉ in giờ
    snprintf(tmp, sizeof tmp, "%s.tmp", path); // tên file tạm: ".../osd.txt.tmp"
    FILE *f = fopen(tmp, "w"); // mở file "osd.txt.tmp" để ghi, "w" = ghi mới (xóa nội dung cũ nếu có)
    if (!f) return;
    fputs(line, f);    //ghi chuỗi line vào file .tmp
    fclose(f);         // đóng = chắc chắn đã ghi hết xuống file
    rename(tmp, path); // đổi tên osd.txt.tmp -> osd.txt (thay file cũ trong 1 bước)
}

// json_bool – đổi số thành chữ "true" / "false" để ghi vào JSON. Khác 0 -> "true", 0 -> "false"
static const char *json_bool(int b) { return b ? "true" : "false"; }

/* JSON cho /api/status (trang web gọi mỗi 3 s) */
/*
 * status_json – viết toàn bộ trạng thái hiện tại thành một chuỗi JSON cho trang web
 *
 * Input : buf = mảng nhận chuỗi JSON (web.c đưa vào, 2048 byte)
 *         n   = kích thước buf
 * Output: độ dài chuỗi đã viết (nội dung nằm trong buf)
 * Ai gọi: thread web (web.c), mỗi khi điện thoại hỏi GET /api/status (trang web hỏi mỗi 3 s)
 *
 * GỌI LẠI (callback): main() đưa TÊN HÀM status_json cho web_start(). web.c cất nó vào con trỏ hàm
 * w->status_fn, khi cần thì gọi w->status_fn(buf, sizeof buf). Nhờ vậy web.c không cần biết app có gì
 * bên trong, cũng không cần include header của mọi module.
 *
 * JSON là dạng chữ trang web (JavaScript) đọc được, vd: {"time":"2026-12-21 14:30:05.123","recording":true,"fps":30.0,...}
 * Trong chuỗi C, \" là một dấu ngoặc kép " (viết \ để không bị hiểu là hết chuỗi).
 *
 * LƯU Ý: hàm chạy trong thread web và đọc thẳng các trường của module khác mà không khóa (mục A20).
 * Số đọc được có thể lệch một chút so với đúng lúc đó, chỉ ảnh hưởng hiển thị.
 */
static int status_json(char *buf, size_t n)
{
    const config_t *c = &app.cfg;
    const gps_fix_t *g = &app.gps.fix;
    char now[40];
    int nseg;
    size_t rb_bytes;
    uint64_t loop_b, events_b; // uint64_t = số nguyên không âm 64 bit (dung lượng có thể > 4 GB)
    double span, freep, soc_temp = -273; /* -273 = không đọc được */
    // gom số liệu trước. Các hàm này nhận ĐỊA CHỈ biến (&...) để điền kết quả vào
    real_time_ms_str(now, sizeof now);                         // giờ thực đến mili giây
    ringbuf_stats(&app.rb, &rb_bytes, &span);                  // bộ đệm đang giữ bao nhiêu byte, bao nhiêu giây
    storage_info(&app.st, &freep, &loop_b, &events_b, &nseg);  // % thẻ trống, dung lượng loop/ và events/, số segment
    soc_temperature(&soc_temp);                                // đọc không được thì giữ -273

    // VIẾT NỐI TIẾP TỪNG ĐOẠN: k = số byte đã viết. Mỗi lần snprintf viết tiếp vào buf + k
    // (địa chỉ ngay sau phần đã viết), chỗ còn lại là n - k. snprintf trả số ký tự vừa viết -> cộng vào k.
    // Toàn bộ JSON chỉ khoảng 600 byte, buf có 2048 nên luôn đủ chỗ
    int k = 0; /* số byte đã viết */
    /* ghi hình */
    // "recording": true nếu khung hình gần nhất cách đây chưa tới 2 s (camera đang chạy)
    // rb_bytes / 1e6: byte -> MB
    k += snprintf(buf + k, n - k, "{\"time\":\"%s\",\"recording\":%s,\"fps\":%.1f,\"restarts\":%lu,\"buffer_s\":%.1f,\"buffer_mb\":%.1f,",
                  now, json_bool(mono_now() - app.rec.last_frame_t < 2), app.fps, app.rec.restarts, span, rb_bytes / 1e6);
    /* sự kiện */
    k += snprintf(buf + k, n - k, "\"imu\":%s,\"events\":%u,\"clips\":%u,\"clip_state\":\"%s\",",
                  json_bool(app.imu.ok), app.ec.events, app.ec.clips, eventclip_state_name(app.ec.state));
    /* thẻ nhớ */
    k += snprintf(buf + k, n - k, "\"segments\":%d,\"loop_mb\":%.0f,\"events_mb\":%.0f,\"free_percent\":%.1f,\"demo_mode\":%d,",
                  nseg, loop_b / 1e6, events_b / 1e6, freep, c->demo_mode);
    /* GPS + đồng hồ */
    // lat, lon gửi luôn cả khi gps_fix = false (khi đó là vị trí cũ); trang web phải xem gps_fix trước
    k += snprintf(buf + k, n - k, "\"gps\":%s,\"gps_fix\":%s,\"gps_sats\":%d,\"lat\":%.6f,\"lon\":%.6f,\"speed_kmh\":%.1f,\"clock_synced\":%s,",
                  json_bool(app.gps.ok), json_bool(g->valid), g->sats, g->lat, g->lon, g->speed_kmh,
                  json_bool(clock_synced()));
    /* cấu hình + CPU */
    // đoạn cuối đóng JSON bằng dấu }
    k += snprintf(buf + k, n - k, "\"segment_s\":%d,\"pre_s\":%.0f,\"post_s\":%.0f,\"crash_dv_kmh\":%.1f,\"width\":%d,\"height\":%d,\"cpu_percent\":%.1f,\"cpu_temp_c\":%.1f}",
                  c->segment_s, c->pre_s, c->post_s, c->det.crash_dv_kmh, c->width, c->height, app.cpu, soc_temp);
    return k;
}

/*
 * main – điểm bắt đầu của chương trình
 *
 * Input : argc = số chữ trên dòng lệnh (tính cả tên chương trình)
 *         argv = mảng các chữ đó. Vd "./dashcam -c test.ini" -> argc = 3, argv[0] = "./dashcam",
 *                argv[1] = "-c", argv[2] = "test.ini"
 * Output: 0 = kết thúc bình thường (hệ điều hành nhận số này)
 * Ai gọi: hệ điều hành, khi bạn chạy ./dashcam
 */
int main(int argc, char **argv)
{
    // ---- 1. chuẩn bị ----
    // printf mặc định gom chữ lại, đầy bộ đệm mới in (khi chuyển ra file hay qua lệnh tee). Dòng này bắt
    // in ngay mỗi khi gặp \n (_IOLBF = theo dòng), để xem log thấy ngay, chương trình chết cũng không mất dòng cuối
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *cfg_path = "config/dashcam.ini"; // mặc định (đường dẫn tính từ thư mục đang đứng khi chạy)
    // tìm "-c <file>" trên dòng lệnh. i bắt đầu từ 1 vì argv[0] là tên chương trình.
    // i + 1 < argc: sau "-c" còn chữ nữa. argv[++i]: tăng i TRƯỚC rồi lấy -> lấy chữ ngay sau "-c",
    // đồng thời vòng for bỏ qua chữ đó ở lượt sau
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "-c") && i + 1 < argc) cfg_path = argv[++i];
    config_t *c = &app.cfg; // tên ngắn
    config_defaults(c); // điền giá trị mặc định cho mọi mục
    if (config_load(c, cfg_path)) fprintf(stderr, "(dùng giá trị mặc định)\n"); // đọc file ini đè lên; lỗi thì vẫn chạy với mặc định
    config_print(c); // in cấu hình đang dùng ra màn hình (để kiểm tra)

    // tạo đường dẫn và thư mục dữ liệu, vd data_dir = /home/pi/dashcam_data:
    //   .../loop    segment video vòng lặp (storage tự xóa khi đầy)
    //   .../events  clip sự kiện (không bao giờ tự xóa)
    char loop_dir[300], events_dir[300], osd_path[300];
    snprintf(loop_dir, sizeof loop_dir, "%s/loop", c->data_dir);
    snprintf(events_dir, sizeof events_dir, "%s/events", c->data_dir);
    // 0755 (số hệ 8) = quyền: chủ được đọc / ghi / vào, người khác đọc / vào.
    // Thư mục có rồi thì mkdir báo lỗi, không sao, bỏ qua
    mkdir(c->data_dir, 0755);
    mkdir(loop_dir, 0755);
    mkdir(events_dir, 0755);
    snprintf(osd_path, sizeof osd_path, "%s/osd.txt", c->data_dir);
    write_osd(osd_path); /* phải có trước khi ffmpeg OSD khởi động */ // ffmpeg không tìm thấy file chữ sẽ báo lỗi và thoát

    // ---- 2. đăng ký xử lý tín hiệu ----
    struct sigaction sa = {0}; // cài đặt xử lý tín hiệu, xóa hết về 0 trước
    sa.sa_handler = on_stop;   // khi có tín hiệu thì gọi on_stop
    sigaction(SIGINT, &sa, NULL);  // Ctrl+C
    sigaction(SIGTERM, &sa, NULL); // lệnh kill, hoặc tắt máy
    sigaction(SIGHUP, &sa, NULL); /* mất kết nối SSH: cũng dừng gọn */
    // SIGPIPE: hệ điều hành gửi khi ta ghi vào một ống (pipe) hay kết nối mà đầu bên kia đã đóng
    // (ffmpeg chết, điện thoại tắt trang web giữa chừng). Mặc định là GIẾT chương trình.
    // SIG_IGN = bỏ qua: lệnh ghi chỉ trả lỗi, module tự xử lý (recorder khởi động lại ffmpeg)
    signal(SIGPIPE, SIG_IGN);

    // ---- 3. tạo bộ đệm và sổ dùng chung (phải có trước khi bật các module dùng chúng) ----
    /* bộ đệm = pre_s + 3 s (keyframe cách 1 s + trễ phát hiện), dư 50 % số ô */
    // 15 s trước sự kiện + 3 s dự phòng = 18 s, vì: clip phải bắt đầu từ một keyframe (khung ảnh đầy đủ,
    // 1 s có 1 cái) nên có thể phải lùi thêm tới 1 s; cộng thời gian detector cần để phát hiện.
    // Số ô = 18 s x 30 khung/s x 1.5 (dư 50 %) + 64 = 874 ô. Khung cũ hơn 18 s tự bị bỏ
    double buf_s = c->pre_s + 3.0;
    ringbuf_init(&app.rb, (int)(buf_s * c->fps * 1.5) + 64, buf_s);
    telemetry_init(&app.tel);

    // ---- 4. bật các module. Mỗi hàm *_start tạo thread riêng rồi trả về ngay ----
    // Thứ tự: module nào nhận địa chỉ của module khác thì bật SAU module đó
    // (vd imu cần &app.ec đã sẵn sàng, vì có sự kiện là gọi eventclip_trigger ngay)
    recorder_start(&app.rec, c, &app.rb, loop_dir);              // camera -> loop/ + bộ đệm
    eventclip_start(&app.ec, &app.rb, &app.tel, c, events_dir);  // đọc bộ đệm + sổ GPS khi có sự kiện
    storage_start(&app.st, loop_dir, events_dir, c->min_free_percent, c->demo_mode);
    imu_task_start(&app.imu, c, &app.ec);                        // sự kiện -> eventclip
    gps_task_start(&app.gps, c, &app.tel);                       // bản ghi -> sổ telemetry
    web_start(&app.web, c->data_dir, c->web_static, c->web_port, status_json); // bật sau cùng: status_json đọc mọi module

    // ---- 5. vòng lặp chính (thread main) ----
    unsigned long last_frames = 0; // số khung lúc tính fps lần trước
    double last_t = mono_now();    // lúc tính fps lần trước (giờ mono)
    time_t last_osd = 0;           // giây (giờ thực) của lần ghi osd.txt trước
    cpu_percent(); /* lấy mốc đầu */ // lần gọi đầu chỉ để cpu_percent nhớ số liệu, kết quả bỏ đi
    while (!g_stop) { // chạy tới khi on_stop bật cờ (Ctrl+C...)
        sleep_ms(200); // thức dậy 5 lần/giây: đủ nhanh để chữ trên video đổi giây đúng lúc, phản ứng Ctrl+C trong 0.2 s
        // time(NULL) đổi giá trị = vừa sang giây mới -> viết lại dòng chữ (giờ trên video nhảy từng giây)
        if (time(NULL) != last_osd) { /* mỗi giây mới: cập nhật dòng chữ in lên video */
            last_osd = time(NULL);
            write_osd(osd_path);
        }
        double now = mono_now();
        // mỗi 5 s: tính fps, % CPU và in một dòng trạng thái
        if (now - last_t >= 5.0) {
            // fps = số khung tăng thêm / số giây đã qua. Vd 150 khung / 5 s = 30 khung/s
            app.fps = (app.rec.frames - last_frames) / (now - last_t);
            last_frames = app.rec.frames;
            last_t = now;
            app.cpu = cpu_percent(); // % CPU trong 5 s vừa qua
            size_t b;
            double span;
            ringbuf_stats(&app.rb, &b, &span);
            // 2 chuỗi "..." "..." viết liền nhau được C nối thành 1 chuỗi (để xuống dòng cho dễ đọc)
            printf("[trạng thái] %.1f khung/s, đệm %.1f s (%.1f MB), sự kiện %u, clip %u (%s), khởi động lại %lu, "
                   "GPS %s %d vệ tinh %.0f km/h\n", app.fps, span, b / 1e6, app.ec.events, app.ec.clips,
                   eventclip_state_name(app.ec.state), app.rec.restarts, app.gps.fix.valid ? "FIX" : "chưa fix",
                   app.gps.fix.sats, app.gps.fix.speed_kmh);
        }
    }

    // ---- 6. tắt gọn, theo thứ tự (mỗi hàm *_stop chờ thread của module đó thoát hẳn) ----
    printf("Đang dừng ...\n");
    imu_task_stop(&app.imu);   // 1. không sinh sự kiện mới nữa
    gps_task_stop(&app.gps);   // 2. không ghi sổ telemetry nữa
    web_stop(&app.web);        // 3. thread web không gọi status_json nữa (hàm này đọc bộ đệm, sẽ bị hủy ở cuối)
    recorder_stop(&app.rec);   // 4. dừng camera + ffmpeg, không đẩy khung mới vào bộ đệm nữa
    ringbuf_close(&app.rb);    // 5. đánh thức eventclip nếu nó đang chờ khung mới (nếu không nó chờ thêm tới 2 s)
    eventclip_stop(&app.ec);   // 6. clip đang quay dở thì dừng sớm với phần đã có, xuất MP4 + GPX + JSON rồi mới thoát
    storage_stop(&app.st);     // 7. dừng dọn thẻ
    ringbuf_destroy(&app.rb);  // 8. sau cùng: không còn ai dùng bộ đệm -> giải phóng bộ nhớ các khung
    printf("Đã dừng: %lu khung, %lu keyframe, %u clip\n", app.rec.frames, app.rec.keyframes, app.ec.clips);
    return 0;
}
