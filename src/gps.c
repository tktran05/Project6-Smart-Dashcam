/*
 * gps.c – đọc module GPS qua cổng UART, đổi thành tọa độ + tốc độ cho các phần khác dùng (khai báo ở gps.h)
 *
 * ĐƯỜNG ĐI CỦA DỮ LIỆU (đọc từ trên xuống):
 *
 *   module GPS NEO-6M
 *      |  dây UART, 9600 bit/s, mỗi giây gửi vài câu chữ dạng "$GPRMC,...*5C\r\n" (gọi là câu NMEA)
 *      v
 *   gps_open()           mở cổng /dev/serial0 và cài đặt tốc độ
 *   gps_read_line()      gom các byte rời rạc thành 1 dòng hoàn chỉnh
 *   nmea_parse()         kiểm tra câu có hỏng không, tách ra lấy số
 *      |-- nmea_checksum_ok()   câu có bị hỏng trên đường dây không?
 *      |-- split()              cắt câu tại các dấu phẩy
 *      '-- nmea_to_deg()        đổi tọa độ NMEA sang độ thập phân
 *      |
 *      v
 *   run()  = thread GPS, lặp mãi các bước trên, rồi đưa kết quả ra 2 nơi:
 *      |-- t->fix           KẾT QUẢ MỚI NHẤT (chỉ 1 bản, có tin mới là ghi đè)
 *      |                      main.c write_osd()    -> dòng chữ in lên video
 *      |                      main.c status_json()  -> thẻ GPS trên trang web
 *      '-- telemetry_add()  SỔ NHẬT KÝ 10 phút (telemetry.c)
 *                             eventclip.c lấy ra bằng telemetry_range() -> exporter.c ghi file .gpx cho clip
 *
 * Hàm có chữ "static" ở đầu: chỉ dùng được trong file gps.c này.
 * Hai hàm không có static (gps_task_start, gps_task_stop) là "cửa" để main.c bật / tắt phần GPS.
 *
 * VÀI KÝ HIỆU C HAY GẶP TRONG FILE:
 *   p->x          lấy trường x của struct mà con trỏ p trỏ tới, viết tắt của (*p).x
 *   *p            giá trị tại chỗ p trỏ tới;   &a = địa chỉ của a
 *   !p            đúng khi p là NULL (hoặc bằng 0)
 *   dk ? a : b    nếu dk đúng thì lấy a, sai thì lấy b
 *   A && B        A sai thì C dừng luôn, KHÔNG tính B (nhờ vậy viết được "có rồi mới dùng")
 *   chuỗi C       là mảng char, kết thúc bằng một byte có giá trị 0
 */
#include "gps.h"

#include <errno.h>      // errno, EINTR: mã lỗi của hệ điều hành
#include <fcntl.h>      // open() và các cờ O_...
#include <math.h>       // floor()
#include <poll.h>       // poll(): chờ có dữ liệu, có giới hạn thời gian
#include <stdio.h>
#include <stdlib.h>     // atof, atoi, strtoul: đổi chuỗi thành số
#include <string.h>
#include <sys/stat.h>   // mkdir()
#include <termios.h>    // cài đặt cổng UART
#include <unistd.h>     // read(), close()

#include "timeutil.h"   // mono_now(), sleep_ms(), real_time_str()

/*
 * nmea_checksum_ok – kiểm tra câu NMEA có bị hỏng trên đường dây không
 *
 * Input : line = 1 câu NMEA (chuỗi C, đã bỏ \r\n ở cuối), ví dụ:
 *         $GPRMC,030000.00,A,2100.3060,N,10550.5740,E,0.00,35.0,101226,,,A*5C
 *         (5C ở sau dấu * là checksum do module GPS tính sẵn và gửi kèm)
 * Output: 1 = câu nguyên vẹn, 0 = câu hỏng hoặc không phải câu NMEA
 * Ai gọi: nmea_parse(), là việc đầu tiên trước khi tin vào nội dung câu
 *
 * Cách làm: checksum là XOR dồn của mọi ký tự nằm giữa $ và * (không tính $ và *).
 * Mình tự tính lại rồi so với số GPS gửi kèm: khớp thì câu nguyên vẹn, lệch thì có ký tự bị hỏng.
 */
static int nmea_checksum_ok(const char *line)
{
    if (line[0] != '$') return 0; // câu NMEA luôn bắt đầu bằng $
    const char *star = strchr(line, '*'); // strchr tìm ký tự *, trả về con trỏ tới nó, NULL nếu không có

    // phải có dấu *, và sau nó đủ 2 ký tự. star[1], star[2] = 1 và 2 ký tự đứng sau dấu *
    // nếu chuỗi hết sớm thì gặp byte 0 kết thúc -> !star[1] đúng -> coi là câu hỏng
    if (!star || !star[1] || !star[2]) return 0;

    // x ^= ký tự: XOR ký tự đó vào x. Ký tự thật ra là một số 0–255, ví dụ 'G' = 0x47, 'P' = 0x50,
    // 0x47 ^ 0x50 = 0x17. Duyệt hết câu thì x là một số 8 bit "tóm tắt" cả câu.
    // p = line + 1: bắt đầu từ ký tự ngay sau $;  p < star: dừng trước dấu *
    // (unsigned char): ép kiểu để luôn là số không âm (char thường có thể mang số âm)
    unsigned x = 0;
    for (const char *p = line + 1; p < star; p++) x ^= (unsigned char)*p;

    char hex[3] = {star[1], star[2], 0}; // ghép 2 ký tự sau * thành chuỗi "5C", số 0 ở cuối để kết thúc chuỗi
    // strtoul(chuỗi, NULL, 16): đọc chuỗi viết ở hệ 16 thành số, "5C" -> 92. Phép == cho ra 1 nếu bằng, 0 nếu khác
    return strtoul(hex, NULL, 16) == x;
}

/*
 * nmea_to_deg – đổi tọa độ kiểu NMEA (độ + phút viết dính liền) sang độ thập phân
 *
 * Input : f    = chuỗi tọa độ, dạng ddmm.mmmm (vĩ độ) hoặc dddmm.mmmm (kinh độ)
 *         hemi = bán cầu: 'N' bắc, 'S' nam, 'E' đông, 'W' tây (không phải hướng xe đang đi)
 * Output: độ thập phân; nam và tây là số âm. Đây là dạng Google Maps và file GPX dùng
 * Ai gọi: nmea_parse(), 2 lần: một cho vĩ độ, một cho kinh độ
 *
 * Ví dụ "2100.3060", 'N' nghĩa là 21 độ 00.3060 phút. 1 độ = 60 phút nên = 21 + 0.3060/60 = 21.0051
 */
static double nmea_to_deg(const char *f, char hemi)
{
    double v = atof(f);                       // chuỗi -> số thực: 2100.3060
    double deg = floor(v / 100.0);            // 2100.3060 / 100 = 21.003..., floor bỏ phần lẻ -> 21 (độ)
    double d = deg + (v - deg * 100.0) / 60.0; // 2100.3060 - 2100 = 0.3060 (phút), chia 60 ra độ rồi cộng vào
    return (hemi == 'S' || hemi == 'W') ? -d : d; // nam / tây thì đổi dấu thành số âm
}

/*
 * split – cắt 1 câu thành các trường tại dấu phẩy
 *
 * Input : s   = câu cần cắt. CHÚ Ý: chuỗi này BỊ SỬA (dấu phẩy bị thay bằng 0)
 *         f   = mảng con trỏ để nhận kết quả: f[0], f[1]... trỏ tới đầu từng trường
 *         max = sức chứa của mảng f, để không ghi tràn ra ngoài mảng
 * Output: số trường tìm được (và nội dung mảng f)
 * Ai gọi: nmea_parse()
 *
 * char **f: f là mảng mà mỗi phần tử là một char* (một chuỗi).
 * Hàm không chép chữ đi đâu cả, chỉ đánh dấu ngay trong s:
 *   trước:  $GPRMC,030000.00,A,2100.3060
 *   sau  :  $GPRMC0030000.000A02100.3060     (mỗi dấu phẩy thành byte kết thúc chuỗi, ở đây vẽ là 0)
 *           ^      ^         ^ ^
 *           f[0]   f[1]   f[2] f[3]
 * Hai dấu phẩy liền nhau ",," cho ra một trường rỗng "", nên số thứ tự các trường không bị lệch.
 * Không dùng strtok() có sẵn của C vì strtok bỏ qua trường rỗng.
 */
static int split(char *s, char **f, int max)
{
    int n = 0;
    f[n++] = s; // trường đầu tiên bắt đầu ngay đầu câu. f[n++] = dùng n làm chỉ số trước, rồi mới tăng n
    for (char *p = s; *p && n < max; p++) // *p khác 0 nghĩa là chưa hết chuỗi
        if (*p == ',') { *p = 0; f[n++] = p + 1; } // cắt tại dấu phẩy; trường mới bắt đầu ở ký tự kế tiếp
    return n;
}

/*
 * nmea_parse – đọc hiểu 1 câu NMEA và cập nhật kết quả GPS
 *
 * Input : line = 1 câu NMEA (chỉ đọc, không sửa)
 *         fx   = địa chỉ kết quả GPS cần cập nhật (run() truyền vào &t->fix)
 * Output: 1 = đây là câu RMC; 0 = câu loại khác, hoặc câu hỏng
 *         Kết quả thật sự (tọa độ, tốc độ...) được ghi vào *fx
 * Ai gọi: run(), mỗi khi đọc được 1 dòng
 *
 * Chỉ dùng 2 loại câu, các câu khác bỏ qua:
 *   RMC: vị trí + tốc độ. Mỗi giây 1 câu nên run() dùng nó làm "nhịp 1 giây"
 *     $GPRMC, 030000.00, A, 2100.3060, N, 10550.5740, E, 0.00, 35.0, 101226, , , A
 *      f[0]     f[1]   f[2]   f[3]   f[4]   f[5]    f[6] f[7]  f[8]   f[9]
 *      loại     giờ    A/V   vĩ độ  bán cầu kinh độ  ..  knot  hướng  ngày        -> tách ra n = 13 trường
 *     A = đã định vị được, V = chưa (trong nhà, mới bật máy)
 *   GGA: lấy số vệ tinh ở f[7]
 *     $GPGGA,030000.00,2100.3060,N,10550.5740,E,1,08,1.0,10.0,M,,M,,*48   -> f[7] = "08" là 8 vệ tinh
 *
 * Giờ trong câu GPS không được dùng: giờ trên video lấy từ đồng hồ của Pi (RTC / Internet).
 */
static int nmea_parse(const char *line, gps_fix_t *fx)
{
    if (!nmea_checksum_ok(line)) return 0; // câu hỏng thì bỏ, giữ nguyên kết quả cũ

    // chép sang s vì split() sẽ sửa chuỗi, mà line là const (không được sửa)
    char s[128];
    if (strlen(line) >= sizeof s) return 0; // câu chuẩn tối đa 82 ký tự; dài hơn s thì bỏ, nếu chép sẽ ghi tràn mảng
    strcpy(s, line);
    *strchr(s, '*') = 0; // đặt 0 vào chỗ dấu * để cắt bỏ phần checksum (chắc chắn có * vì đã kiểm tra ở trên)

    char *f[24];            // chỗ cho tối đa 24 trường
    int n = split(s, f, 24); // n = số trường tách được

    // f[0] là tên câu, ví dụ "$GPRMC" (6 ký tự). Ngắn hơn 6 thì f[0] + 3 có thể trỏ ra ngoài phần chữ
    if (strlen(f[0]) < 6) return 0;
    // f[0] + 3 = nhảy qua 3 ký tự đầu "$GP", còn "RMC". Nhờ vậy "$GNRMC" của loại GPS khác cũng nhận được
    const char *type = f[0] + 3;

    // strcmp trả 0 khi hai chuỗi GIỐNG nhau, nên !strcmp(...) nghĩa là "giống nhau"
    if (!strcmp(type, "RMC") && n >= 10) { // n >= 10 để chắc chắn các trường f[2]..f[7] có thật
        // hợp lệ khi: trạng thái là 'A', VÀ vĩ độ không rỗng, VÀ kinh độ không rỗng
        // (*f[3] là ký tự đầu của trường 3, bằng 0 nếu trường đó rỗng)
        fx->valid = f[2][0] == 'A' && *f[3] && *f[5];
        if (fx->valid) {
            fx->lat = nmea_to_deg(f[3], f[4][0]); // vĩ độ; f[4][0] = ký tự đầu của trường 4: 'N' hoặc 'S'
            fx->lon = nmea_to_deg(f[5], f[6][0]); // kinh độ; 'E' hoặc 'W'
            fx->speed_kmh = atof(f[7]) * 1.852;   // GPS gửi tốc độ theo knot (hải lý/giờ), 1 knot = 1.852 km/h
        } else {
            // chưa định vị (f[2] = "V"): tốc độ về 0, còn lat/lon giữ giá trị cũ.
            // Không sao vì nơi dùng đều xem valid trước
            fx->speed_kmh = 0;
        }
        return 1;
    }
    if (!strcmp(type, "GGA") && n >= 10) fx->sats = atoi(f[7]); // câu GGA thì lưu số vệ tinh. atoi: chuỗi -> số nguyên, "08" -> 8
    return 0; // không phải RMC
}

/* gps_t – một cổng GPS đang mở. Chỉ dùng trong file này, biến thật nằm trong run() */
typedef struct {
    char buf[512];     // "thùng chứa tạm": byte đã đọc từ UART nhưng chưa đủ 1 dòng
    size_t len;        // trong buf đang có bao nhiêu byte (size_t: số nguyên không âm, dùng cho kích thước)
    int fd;            // số hiệu cổng UART do open() trả về, đưa cho read(), poll(), close()
    FILE *log;         // file ghi lại NMEA thô (NULL = không ghi)
} gps_t;

/*
 * baud_const – đổi tốc độ (số thường) sang hằng số mà Linux hiểu
 *
 * Input : b = tốc độ bit/giây, lấy từ config/dashcam.ini, mục [gps] baud (NEO-6M là 9600)
 * Output: hằng số tương ứng B9600, B38400... (speed_t là kiểu của chúng); số lạ thì dùng B9600
 * Ai gọi: gps_open()
 * Cần hàm này vì hàm cài đặt UART của Linux không nhận số 9600, chỉ nhận hằng số B9600.
 */
static speed_t baud_const(int b)
{
    switch (b) {
    case 4800: return B4800;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
    default: return B9600;
    }
}

/*
 * gps_open – mở cổng UART nối với GPS và cài đặt cho đúng tốc độ, đúng chế độ
 *
 * Input : g        = địa chỉ biến gps_t để hàm điền kết quả vào
 *         device   = tên cổng, "/dev/serial0" (trên Linux, cổng phần cứng được dùng như một file)
 *         baud     = tốc độ, 9600
 *         log_path = file ghi NMEA thô; chuỗi rỗng "" = không ghi
 * Output: 0 = mở được, -1 = lỗi (đã in lý do)
 * Ai gọi: run(), một lần khi thread bắt đầu
 */
static int gps_open(gps_t *g, const char *device, int baud, const char *log_path)
{
    memset(g, 0, sizeof(*g)); // ghi 0 vào toàn bộ struct: len = 0, log = NULL

    // các cờ ghép với nhau bằng | (OR bit):
    //   O_RDONLY  chỉ đọc, không gửi gì cho GPS
    //   O_NOCTTY  đừng coi cổng này là bàn phím điều khiển chương trình
    //   O_CLOEXEC các chương trình con (ffmpeg, rpicam-vid) không được giữ cổng này
    g->fd = open(device, O_RDONLY | O_NOCTTY | O_CLOEXEC);
    if (g->fd < 0) { perror(device); return -1; } // perror in lý do, ví dụ "/dev/serial0: No such file or directory"

    // cài đặt UART theo 3 bước: lấy cài đặt hiện tại ra t -> sửa t -> ghi t trở lại cổng
    struct termios t;
    tcgetattr(g->fd, &t); // bước 1: lấy ra
    // bước 2: sửa
    cfmakeraw(&t); // chế độ "thô": nhận byte nào đưa nguyên byte đó, Linux không tự sửa ký tự hay xử lý phím Ctrl
    // UART không có dây xung nhịp nên hai bên phải hẹn trước tốc độ; sai tốc độ thì chỉ nhận được ký tự rác
    cfsetispeed(&t, baud_const(baud)); // tốc độ nhận
    cfsetospeed(&t, baud_const(baud)); // tốc độ gửi
    t.c_cflag |= CLOCAL | CREAD; // CREAD: bật phần nhận;  CLOCAL: bỏ qua các dây điều khiển modem (mình không nối)
    // VMIN = 0, VTIME = 0: read() có bao nhiêu trả bấy nhiêu, không đứng chờ. Việc chờ để cho poll() lo
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    tcsetattr(g->fd, TCSANOW, &t); // bước 3: ghi lại, có hiệu lực ngay (TCSANOW)

    tcflush(g->fd, TCIFLUSH); // đổ bỏ dữ liệu cũ đã nhận trước đó, có thể là rác do sai tốc độ

    if (*log_path) g->log = fopen(log_path, "a"); // *log_path khác 0 = tên không rỗng; "a" = ghi nối vào cuối file
    return 0;
}

/*
 * gps_read_line – lấy ra 1 dòng hoàn chỉnh từ UART
 *
 * Input : g         = cổng GPS đang mở (trong đó có thùng chứa tạm g->buf)
 *         line      = mảng để hàm ghi dòng đọc được vào
 *         n         = kích thước mảng line
 *         timeout_s = chờ tối đa bao nhiêu giây
 * Output: > 0 = độ dài dòng;  0 = hết giờ chưa có dòng nào (hoặc dòng trống);  -1 = lỗi đọc cổng
 * Ai gọi: run(), liên tục, mỗi lần chờ tối đa 0.5 s
 *
 * Vì sao cần: UART đưa dữ liệu từng mẩu, có khi nửa câu, có khi một câu rưỡi. Ví dụ:
 *   lần đọc 1: "$GPRMC,0300"                  -> chưa có \n, cất vào buf, chờ tiếp
 *   lần đọc 2: "00.00,A,...*5C\r\n$GPGG"      -> có \n: trả ra câu RMC, giữ "$GPGG" lại trong buf cho lần sau
 */
static int gps_read_line(gps_t *g, char *line, size_t n, double timeout_s)
{
    double end = mono_now() + timeout_s; // thời điểm phải bỏ cuộc (mono_now: đồng hồ chỉ chạy tới, đơn vị giây)
    for (;;) { // lặp vô hạn, chỉ thoát bằng return
        // ---- phần 1: trong buf đã có đủ 1 dòng chưa? ----
        char *nl = memchr(g->buf, '\n', g->len); // tìm \n trong len byte đầu. Không dùng strchr vì buf không có số 0 kết thúc
        if (nl) {
            size_t k = (size_t)(nl - g->buf); // trừ 2 con trỏ = khoảng cách = số byte đứng trước \n
            size_t c = k < n - 1 ? k : n - 1; // số byte sẽ chép: không vượt sức chứa của line (chừa 1 chỗ cho số 0)
            memcpy(line, g->buf, c);
            line[c] = 0; // thêm số 0 để line thành chuỗi C
            // GPS kết thúc dòng bằng \r\n nên còn dư \r ở cuối -> bỏ. --c: giảm c trước rồi mới dùng
            if (c && line[c - 1] == '\r') line[--c] = 0;

            // dồn phần còn lại (sau \n) về đầu buf. Dùng memmove vì vùng nguồn và đích chồng lên nhau
            memmove(g->buf, nl + 1, g->len - k - 1);
            g->len -= k + 1; // bớt đi k byte của dòng và 1 byte \n

            // ghi dòng thô ra file log; fflush = đẩy xuống file ngay, không để đọng trong bộ nhớ
            if (g->log && c) { fprintf(g->log, "%s\n", line); fflush(g->log); }
            return (int)c;
        }

        // ---- phần 2: chưa đủ dòng -> chờ thêm byte ----
        if (g->len >= sizeof g->buf - 1) g->len = 0; // buf đầy mà vẫn không có \n: toàn rác, đổ bỏ hết
        double left = end - mono_now(); // còn được chờ bao lâu
        if (left <= 0) return 0;
        // poll: ngủ cho tới khi cổng fd có dữ liệu để đọc (POLLIN), hoặc hết giờ. Trong lúc ngủ không tốn CPU
        // tham số: danh sách cổng cần chờ, số cổng (1), thời gian tính bằng mili giây (+1 để làm tròn lên)
        struct pollfd p = {g->fd, POLLIN, 0};
        int r = poll(&p, 1, (int)(left * 1000) + 1);
        if (r < 0 && errno == EINTR) continue; // đang chờ thì bị tín hiệu chen ngang, không phải lỗi -> quay lại đầu vòng
        if (r <= 0) return 0; // 0 = hết giờ, < 0 = lỗi khác

        // ---- phần 3: có dữ liệu -> đọc NỐI vào sau phần đang có, rồi quay lại phần 1 ----
        // g->buf + g->len = vị trí trống đầu tiên; tham số thứ 3 = còn chứa được tối đa bao nhiêu byte
        ssize_t m = read(g->fd, g->buf + g->len, sizeof g->buf - 1 - g->len); // m = số byte thật sự đọc được
        if (m < 0 && errno == EINTR) continue;
        if (m <= 0) return -1; // poll báo có dữ liệu mà không đọc được gì: cổng đã hỏng
        g->len += (size_t)m;
    }
}

/*
 * gps_close – đóng cổng UART và file log
 * Input : g = cổng đang mở.  Output: không có
 * Ai gọi: run(), khi cổng bị lỗi hoặc khi dừng chương trình
 */
static void gps_close(gps_t *g)
{
    close(g->fd);
    if (g->log) fclose(g->log); // chỉ đóng nếu đã mở
}

/* ---------------- luồng GPS ---------------- */

/*
 * run – thân của thread GPS: đọc GPS mãi cho đến khi có lệnh dừng
 *
 * Input : arg = địa chỉ struct gps_task_t (biến app.gps trong main.c), do gps_task_start() truyền vào.
 *               pthread bắt buộc hàm thread có dạng "void *ten(void *)" nên phải nhận void* rồi đổi kiểu lại
 * Output: luôn NULL (không ai dùng). Kết quả thật nằm ở t->fix, t->ok và sổ telemetry
 * Ai gọi: không gọi trực tiếp; pthread_create() trong gps_task_start() cho nó chạy song song với main
 *
 * Mỗi vòng lặp: đọc 1 dòng -> phân tích -> mất tín hiệu quá lâu thì xóa vị trí -> mỗi giây ghi 1 bản ghi vào sổ
 */
static void *run(void *arg)
{
    gps_task_t *t = arg;         // đổi void* về đúng kiểu để dùng được t->...
    const config_t *c = t->cfg;  // cấu hình đọc từ dashcam.ini
    gps_t g;
    char log_path[400] = "";     // chuỗi rỗng = không ghi log

    // [gps] log = 1: ghi NMEA thô để xem lại, tìm lỗi sau chuyến đi. Tên file theo giờ chạy chương trình:
    // <data_dir>/gps/nmea_20261220_083000.nmea
    if (c->gps_log) {
        char dir[300], ts[32];
        snprintf(dir, sizeof dir, "%s/gps", c->data_dir); // snprintf: giống printf nhưng ghi vào mảng, không bao giờ tràn
        mkdir(dir, 0755); // tạo thư mục; đã có sẵn thì lệnh lỗi nhưng không sao. 0755 = quyền: mình ghi được, người khác chỉ đọc
        real_time_str(ts, sizeof ts, "%Y%m%d_%H%M%S");
        snprintf(log_path, sizeof log_path, "%s/nmea_%s.nmea", dir, ts);
    }

    // mở cổng, truyền &g để gps_open điền vào g.
    // gps_open trả 0 khi thành công; phép so sánh "== 0" cho ra 1 nếu đúng -> ok = 1 nghĩa là GPS mở được
    t->ok = gps_open(&g, c->gps_device, c->gps_baud, log_path) == 0;
    if (t->ok) printf("[gps] đọc %s\n", c->gps_device);
    else fprintf(stderr, "[gps] không mở được GPS – chữ trên clip chỉ có giờ\n"); // không có GPS vẫn quay phim bình thường

    // last_rec: lần cuối ghi 1 bản ghi vào sổ;  last_rmc: lần cuối nhận được câu RMC
    double last_rec = mono_now(), last_rmc = last_rec;
    char line[256];

    while (!t->stop) { // stop là volatile int: gps_task_stop() (chạy ở thread main) đặt thành 1 thì vòng này thoát
        // ---- bước 1: đọc 1 dòng, chờ tối đa 0.5 s (chờ ngắn để còn kịp xem lệnh stop) ----
        int n = t->ok ? gps_read_line(&g, line, sizeof line, 0.5) : 0;
        // GPS đang mở thì chờ 1 dòng tối đa 0.5 s, n = độ dài dòng (xem Output của gps_read_line).
        // GPS không mở được (ok = 0) thì n = 0, coi như không có dòng nào
        // cổng bị lỗi giữa chừng: đóng lại, ok = 0 -> web báo GPS "Không có". Không tự mở lại, phải chạy lại chương trình
        if (n < 0) { gps_close(&g); t->ok = 0; }
        if (!t->ok) sleep_ms(500); // không có GPS thì ngủ 0.5 s mỗi vòng, nếu không vòng lặp chạy hết tốc lực, tốn CPU

        // ---- bước 2: phân tích, cập nhật kết quả mới nhất t->fix ----
        double now = mono_now();
        int rmc = n > 0 && nmea_parse(line, &t->fix) == 1;
        // n > 0 (có dòng mới) thì gọi nmea_parse: kiểm tra checksum, lấy số liệu vào t->fix.
        // nmea_parse trả 1 (1 == 1 đúng) nghĩa là vừa xử lý câu RMC -> rmc = 1.
        // n <= 0 thì && dừng ngay ở vế trái, không gọi nmea_parse, rmc = 0

        // ---- bước 3: quá 3 s (đo bằng giờ mono) không thấy câu RMC nào (tuột dây) -> xóa kết quả GPS cũ ----
        // nếu không, video sẽ hiện mãi tốc độ và vị trí cũ như thể vẫn đúng
        if (rmc) last_rmc = now;
        else if (now - last_rmc > 3) {
            t->fix.valid = t->fix.sats = 0; // gán từ phải sang trái: cả hai đều bằng 0
            t->fix.speed_kmh = 0;
        }

        // ---- bước 4: ghi 1 bản ghi vào sổ telemetry ----
        // bình thường: cứ có câu RMC (mỗi giây 1 lần) là ghi.
        // mất GPS: quá 1.5 s chưa ghi gì thì vẫn ghi 1 bản "chưa có vị trí" (1.5 chứ không phải 1.0 để RMC tới trễ một chút không bị ghi thừa)
        if (rmc || now - last_rec >= 1.5) {
            // điền lần lượt theo thứ tự trường của telem_t trong telemetry.h:
            // t_mono, real, gps_valid, lat, lon, speed_kmh
            // now: cùng loại đồng hồ với khung video, nhờ đó eventclip tìm đúng các bản ghi thuộc về clip
            telem_t r = {now, time(NULL), rmc && t->fix.valid, t->fix.lat, t->fix.lon,
                         rmc ? t->fix.speed_kmh : 0};
            telemetry_add(t->tel, &r); // hàm này tự khóa mutex, vì thread eventclip cũng đọc sổ
            last_rec = now;
        }
        // lưu ý: t->fix thì KHÔNG có khóa. write_osd() (thread main) và status_json() (thread web gọi) đọc nó
        // trong lúc thread này ghi, nên có thể (rất hiếm) đọc phải vĩ độ mới đi với kinh độ cũ; lần đọc sau là đúng lại
    }
    if (t->ok) gps_close(&g); // nếu ok = 0 thì chưa mở được, hoặc đã đóng ở trên rồi
    return NULL;
}

/*
 * gps_task_start – bật phần GPS: chuẩn bị gói thông tin (t) rồi tạo thread chạy run()
 *
 * Input : t   = địa chỉ struct của phần GPS (&app.gps trong main.c)
 *         cfg = cấu hình (dùng gps_device, gps_baud, gps_log, data_dir)
 *         tel = địa chỉ sổ nhật ký (&app.tel), để run() ghi bản ghi vào. eventclip dùng chung cuốn sổ này
 * Output: 0 = tạo thread thành công, khác 0 = lỗi. (Mở cổng GPS thất bại thì xem t->ok, không báo ở đây)
 * Ai gọi: main(), lúc khởi động
 */
int gps_task_start(gps_task_t *t, const config_t *cfg, telemetry_t *tel)
{
    memset(t, 0, sizeof(*t)); // stop = 0, ok = 0, fix.valid = 0: chưa có gì
    t->cfg = cfg; // chỉ cất địa chỉ, không chép nội dung
    t->tel = tel;
    // tạo thread mới chạy hàm run. Tham số: nơi cất định danh thread, cài đặt (NULL = mặc định), hàm cần chạy, tham số cho hàm đó
    return pthread_create(&t->th, NULL, run, t);
}

/*
 * gps_task_stop – tắt phần GPS
 *
 * Input : t = struct đã dùng khi gọi gps_task_start().  Output: không có
 * Ai gọi: main(), khi bấm Ctrl+C
 */
void gps_task_stop(gps_task_t *t)
{
    t->stop = 1; // báo cho vòng while trong run() biết phải thoát (chậm nhất khoảng 0.5 s vì còn chờ đọc dòng)
    pthread_join(t->th, NULL); // đứng chờ thread kết thúc hẳn rồi mới đi tiếp
}
