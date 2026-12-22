/*
 * imu.c – đọc cảm biến gia tốc MPU-6050 qua I²C, 100 lần mỗi giây, đưa vào bộ phát hiện sự kiện
 *         (va chạm / phanh gấp). Có sự kiện thì báo cho eventclip để cắt clip. (khai báo ở imu.h)
 *
 * ĐƯỜNG ĐI CỦA DỮ LIỆU (đọc từ trên xuống):
 *
 *   chip MPU-6050 (gắn trong hộp dashcam)
 *      |  dây I²C (pin 3 SDA, pin 5 SCL), địa chỉ chip 0x68. Chip tự đo 100 lần/giây, cất vào thanh ghi
 *      v
 *   imu_open()     mở /dev/i2c-1, kiểm tra chip có trả lời không, cài dải đo, bộ lọc, tần số mẫu
 *      |-- wr()        ghi 1 thanh ghi (cài đặt)
 *      '-- rd()        đọc thanh ghi (lấy số đo)
 *   imu_read()     đọc 6 byte -> 3 số gia tốc ax, ay, az (đơn vị g, 1 g = 9.81 m/s² = trọng lực)
 *      |
 *      v
 *   sample_loop()  cứ đúng 10 ms một lần: đọc 1 mẫu, đưa vào detector_update() (detector.c)
 *      |             detector trả 1 = vừa phát hiện va chạm / phanh gấp
 *      v
 *   eventclip_trigger() (eventclip.c)  ghi events.log + đưa sự kiện vào hàng đợi
 *                                        -> thread eventclip lấy video 15 s trước + 15 s sau thành clip
 *
 *   run() = thread IMU: mở chip -> sample_loop() -> chip hỏng thì đóng, chờ 5 s, mở lại. Lặp tới khi tắt.
 *   t->ok cho trang web biết IMU có đang chạy không (main.c status_json() -> "imu": true/false).
 *
 * Mất IMU thì video vẫn ghi bình thường (recorder.c không phụ thuộc file này), chỉ là không có clip sự kiện.
 *
 * Hàm có chữ "static" ở đầu: chỉ dùng được trong file imu.c này.
 * Hai hàm không có static (imu_task_start, imu_task_stop) là "cửa" để main.c bật / tắt phần IMU.
 *
 * THANH GHI (register) LÀ GÌ?
 *   Trong chip có nhiều ô nhớ nhỏ 1 byte, mỗi ô có một số thứ tự (địa chỉ). Ghi vào ô để CÀI ĐẶT chip
 *   (dải đo, bộ lọc...), đọc ô để LẤY SỐ ĐO. Số thứ tự các ô tra trong tài liệu "MPU-6050 Register Map".
 *
 * VÀI KÝ HIỆU C HAY GẶP TRONG FILE (thêm vào bảng ở gps.c):
 *   0x6B           số viết ở hệ 16 (hex): 0x6B = 107. Tài liệu chip ghi hex nên code cũng ghi hex
 *   a | b          OR từng bit: bit nào ở a HOẶC b là 1 thì kết quả là 1
 *   a & 7          AND từng bit với 7 (= 0b111): chỉ giữ 3 bit thấp nhất, các bit khác về 0
 *   x << 8         dịch các bit sang trái 8 vị trí = nhân 256. Dùng để đặt 1 byte lên "nửa cao" của số 16 bit
 *   err |= v       viết tắt của err = err | v
 *   (short)x       ép x về kiểu short (số nguyên 16 bit CÓ dấu, từ -32768 tới 32767)
 *   {.addr = 5}    điền struct theo TÊN trường, trường không ghi thì bằng 0
 */
#include "imu.h"

#include <errno.h>         // errno: mã lỗi của lần gọi hệ thống gần nhất
#include <fcntl.h>         // open() và cờ O_RDWR
#include <linux/i2c-dev.h> // I2C_SLAVE, I2C_RDWR: các "lệnh" ioctl cho cổng I²C
#include <linux/i2c.h>     // struct i2c_msg, cờ I2C_M_RD
#include <stdio.h>
#include <string.h>        // memset, strerror
#include <sys/ioctl.h>     // ioctl(): gửi lệnh đặc biệt cho một thiết bị (ở đây là cổng I²C)
#include <unistd.h>        // write(), close()

#include "timeutil.h" // mono_now(), mono_sleep_until(), sleep_ms()

// Đặt tên cho địa chỉ các thanh ghi của MPU-6050 (số tra trong Register Map).
// enum { TÊN = số, ... } chỉ là cách đặt tên cho hằng số nguyên: viết REG_PWR_MGMT_1 thay vì 0x6B cho dễ đọc
enum {
    REG_SMPLRT_DIV = 0x19,   // chia tần số mẫu: tần số mẫu = tần số gốc / (1 + giá trị ghi vào)
    REG_CONFIG = 0x1A,       // 3 bit thấp: bộ lọc số DLPF trong chip (lọc bớt rung nhanh)
    REG_ACCEL_CONFIG = 0x1C, // chọn dải đo gia tốc ±2 / 4 / 8 / 16 g
    REG_ACCEL_XOUT_H = 0x3B, /* 6 byte: ax, ay, az (16 bit, byte cao trước) */
    REG_PWR_MGMT_1 = 0x6B,   // quản lý nguồn: reset, ngủ / thức, chọn xung nhịp
    REG_WHO_AM_I = 0x75,     // ô chứa "tên" chip; ở đây chỉ dùng để thử xem chip có trả lời không
};

/* imu_t – một chip IMU đang mở. Chỉ dùng trong file này, biến thật nằm trong run() */
typedef struct {
    int fd, addr;     // fd: số hiệu file của cổng /dev/i2c-1 (open() trả về). addr: địa chỉ chip trên dây I²C (0x68)
    double lsb_per_g; // số đơn vị thô chip trả về ứng với 1 g (phụ thuộc dải đo; ±8 g -> 4096). Dùng để đổi ra g
} imu_t;

/*
 * wr – ghi 1 byte vào 1 thanh ghi của chip (dùng để cài đặt)
 *
 * Input : m   = chip đang mở
 *         reg = địa chỉ thanh ghi (vd REG_PWR_MGMT_1)
 *         val = giá trị cần ghi
 * Output: 0 = ghi được, -1 = lỗi (chip không trả lời, lỏng dây...)
 * Ai gọi: imu_open()
 *
 * Quy ước của MPU-6050: muốn ghi thì gửi liền 2 byte [số thanh ghi, giá trị].
 * write() gửi tới địa chỉ chip đã chọn bằng ioctl(I2C_SLAVE) trong imu_open().
 */
static int wr(imu_t *m, unsigned char reg, unsigned char val)
{
    unsigned char b[2] = {reg, val}; // b[0] = số thanh ghi, b[1] = giá trị
    return write(m->fd, b, 2) == 2 ? 0 : -1; // write trả số byte đã gửi; gửi đủ 2 byte là thành công
}

/*
 * rd – đọc n byte liên tiếp, bắt đầu từ thanh ghi reg (dùng để lấy số đo)
 *
 * Input : m   = chip đang mở
 *         reg = thanh ghi đầu tiên cần đọc
 *         buf = mảng nhận kết quả (phải có chỗ cho ít nhất n byte)
 *         n   = số byte cần đọc. Chip tự tăng địa chỉ: đọc 6 byte từ 0x3B là lấy 0x3B, 0x3C, ... 0x40
 * Output: 0 = đọc được (kết quả nằm trong buf), -1 = lỗi
 * Ai gọi: imu_open() (đọc WHO_AM_I), imu_read() (đọc gia tốc)
 *
 * Muốn đọc thì phải làm 2 việc: (1) gửi số thanh ghi muốn đọc, (2) nhận dữ liệu.
 * Hai việc này phải nằm trong MỘT giao dịch I²C ("repeated start": không thả dây ở giữa). Nếu tách
 * thành write() rồi read() riêng, giữa 2 lần có thể chen vào lệnh khác, đọc nhầm chỗ.
 * Linux cho làm vậy bằng ioctl(I2C_RDWR): đưa cho nó một danh sách thông điệp, nó gửi liền một mạch.
 */
static int rd(imu_t *m, unsigned char reg, unsigned char *buf, int n)
{
    // mảng 2 thông điệp, mỗi thông điệp là 1 struct i2c_msg, điền theo tên trường:
    //   .addr = địa chỉ chip,  .flags = 0 là ghi / I2C_M_RD là đọc,  .len = số byte,  .buf = chỗ lấy / chỗ cất dữ liệu
    // (unsigned short) là ép kiểu cho khớp kiểu của trường trong struct, giá trị không đổi
    struct i2c_msg msgs[2] = {
        {.addr = (unsigned short)m->addr, .flags = 0, .len = 1, .buf = &reg}, // (1) gửi 1 byte: số thanh ghi
        {.addr = (unsigned short)m->addr, .flags = I2C_M_RD, .len = (unsigned short)n, .buf = buf}, // (2) nhận n byte vào buf
    };
    struct i2c_rdwr_ioctl_data x = {.msgs = msgs, .nmsgs = 2}; // gói lại: địa chỉ mảng + số thông điệp
    return ioctl(m->fd, I2C_RDWR, &x) == 2 ? 0 : -1; // ioctl trả số thông điệp đã làm xong; đủ 2 là thành công
}

// imu_close – đóng cổng I²C đã mở trong imu_open(). Ai gọi: imu_open() khi lỗi, run() khi chip hỏng / tắt
static void imu_close(imu_t *m) { close(m->fd); }

/*
 * imu_open – mở cổng I²C, kiểm tra có chip, rồi cài đặt chip để bắt đầu đo
 *            (đánh thức, chọn dải đo ±range_g, bật bộ lọc số DLPF, mẫu nội bộ 100 Hz)
 *
 * Input : m       = struct sẽ được điền (fd, addr, lsb_per_g). Truyền địa chỉ (&imu) để hàm ghi vào được
 *         bus     = số của cổng I²C: 1 -> /dev/i2c-1 (pin 3, 5 của Pi)
 *         addr    = địa chỉ chip: 0x68 (chân AD0 để trống hoặc nối GND), 0x69 nếu AD0 nối 3.3 V
 *         range_g = dải đo 2 / 4 / 8 / 16 (g). Số khác -> dùng 8
 *         dlpf    = mức bộ lọc số trong chip, 0–6 (3 = lọc bỏ rung nhanh hơn khoảng 44 Hz)
 *         (4 số này lấy từ mục [imu] trong config/dashcam.ini)
 * Output: 0 = sẵn sàng đọc, -1 = lỗi (đã in lý do, đã đóng cổng)
 * Ai gọi: run(), lúc đầu và mỗi lần thử kết nối lại
 */
static int imu_open(imu_t *m, int bus, int addr, int range_g, int dlpf)
{
    char dev[32];
    memset(m, 0, sizeof(*m)); // xóa sạch struct về 0 trước khi điền
    snprintf(dev, sizeof dev, "/dev/i2c-%d", bus); // ghép tên file cổng, vd bus = 1 -> dev="/dev/i2c-1"
    m->fd = open(dev, O_RDWR); // trên Linux, cổng I²C cũng mở như một file. O_RDWR = vừa đọc vừa ghi
    if (m->fd < 0) { perror(dev); return -1; } // chưa bật I²C trong raspi-config thì file này không có
    m->addr = addr;
    unsigned char who = 0;
    // 2 bước, bước nào lỗi cũng vào nhánh báo lỗi (|| dừng ngay nếu vế trái đã đúng):
    //   ioctl(I2C_SLAVE, addr): chọn địa chỉ chip cho các lần write() sau (wr() dùng)
    //   rd(WHO_AM_I): thử đọc 1 byte. Đọc được = có chip trả lời ở địa chỉ này
    // Không so giá trị who: MPU-6050 thật trả 0x68, chip bạn đang dùng trả 0x74 (họ MPU-6500) vẫn chạy được
    if (ioctl(m->fd, I2C_SLAVE, addr) < 0 || rd(m, REG_WHO_AM_I, &who, 1)) {
        fprintf(stderr, "[imu] không thấy MPU-6050 ở bus %d, 0x%02x (kiểm tra dây pin 1/3/5/9)\n", bus, addr);
        imu_close(m); // đã mở thì phải đóng trước khi thoát, nếu không mỗi lần thử lại sẽ "rò" một fd
        return -1;
    }

    // chọn dải đo. Chip trả số 16 bit có dấu (-32768..32767), số đó trải đều trên cả dải đo:
    //   ±8 g -> 32768 / 8 = 4096 đơn vị ứng với 1 g. Dải càng rộng thì đo được cú va mạnh hơn nhưng kém mịn hơn.
    //   afs = mã ghi vào thanh ghi ACCEL_CONFIG (bit 3 và 4) để chọn dải
    unsigned char afs;
    switch (range_g) { // switch: nhảy tới case trùng giá trị range_g; break = ra khỏi switch
    case 2: afs = 0x00; m->lsb_per_g = 16384; break;
    case 4: afs = 0x08; m->lsb_per_g = 8192; break;
    case 16: afs = 0x18; m->lsb_per_g = 2048; break;
    default: afs = 0x10; m->lsb_per_g = 4096; break; /* ±8 g */ // default: không trùng case nào (gồm cả 8)
    }

    // cài đặt chip. Mỗi wr() trả 0 hoặc -1; err |= ... gom lại: chỉ cần 1 lệnh lỗi là err khác 0,
    // cuối cùng kiểm tra err 1 lần thay vì if sau từng dòng
    int err = wr(m, REG_PWR_MGMT_1, 0x80);                     /* reset */ // bit 7 = 1: đưa mọi thanh ghi về mặc định
    sleep_ms(100); // chờ chip reset xong
    err |= wr(m, REG_PWR_MGMT_1, 0x01);                        /* thức dậy, xung nhịp PLL */
    // sau reset chip đang NGỦ (bit 6 = 1, để tiết kiệm điện). Ghi 0x01: bit ngủ = 0 -> thức;
    // 3 bit thấp = 1 -> dùng xung nhịp lấy từ con quay trục X, ổn định hơn bộ dao động 8 MHz bên trong
    err |= wr(m, REG_CONFIG, (unsigned char)(dlpf & 7));       /* bộ lọc số trong chip */ // & 7: chỉ giữ 3 bit, ghi số lạ cũng không đụng bit khác
    // LƯU Ý: trên MPU-6050 thật, thanh ghi này lọc cả gia tốc. Chip bạn đang dùng (WHO_AM_I = 0x74, họ MPU-6500)
    // thì thanh ghi này chỉ lọc con quay; bộ lọc gia tốc nằm ở thanh ghi khác (0x1D) mà code chưa ghi
    // (mục A15 trong bản review, chưa sửa)
    err |= wr(m, REG_SMPLRT_DIV, 9);                           /* 1 kHz / (1 + 9) = 100 Hz */
    // 1 kHz là tần số gốc khi bộ lọc bật (dlpf 1–6). dlpf = 0 thì tần số gốc là 8 kHz -> 800 Hz,
    // nhưng sample_loop vẫn chỉ đọc 100 lần/giây nên không sao.
    // Số 9 viết cứng: nếu đổi rate_hz trong config khác 100 thì chip vẫn đo 100 Hz
    err |= wr(m, REG_ACCEL_CONFIG, afs);                       /* dải đo */
    sleep_ms(100);                                             /* bỏ qua mẫu đầu sau khi thức dậy */
    if (err) {
        fprintf(stderr, "[imu] lỗi ghi thanh ghi: %s\n", strerror(errno)); // strerror: mã lỗi errno -> câu chữ
        imu_close(m);
        return -1;
    }
    return 0;
}

/*
 * imu_read – đọc 1 mẫu gia tốc 3 trục, đổi ra đơn vị g
 *
 * Input : m      = chip đang mở (đã imu_open thành công)
 *         acc_g  = mảng 3 số double để nhận kết quả: acc_g[0] = ax, acc_g[1] = ay, acc_g[2] = az
 *                  (tham số mảng trong C thực ra là con trỏ tới mảng của người gọi -> hàm ghi thẳng vào đó)
 * Output: 0 = đọc được, -1 = lỗi đọc (acc_g không được điền)
 * Ai gọi: sample_loop(), 100 lần mỗi giây
 *
 * Ví dụ: để yên, mặt chip nằm ngang thì đọc được khoảng ax = 0, ay = 0, az = 1 g (trọng lực).
 */
static int imu_read(imu_t *m, double acc_g[3])
{
    unsigned char b[6];
    // đọc cả 6 byte trong 1 lần để 3 trục thuộc cùng một lần đo (đọc từng trục riêng thì chip có thể
    // cập nhật mẫu mới ở giữa). Thứ tự: [X cao, X thấp, Y cao, Y thấp, Z cao, Z thấp]
    if (rd(m, REG_ACCEL_XOUT_H, b, 6)) return -1;
    // với trục i: byte cao b[2*i], byte thấp b[2*i + 1]  (i = 0 -> b[0], b[1];  i = 1 -> b[2], b[3]; ...)
    //   b[2*i] << 8           đẩy byte cao lên 8 bit trên:     0x08 -> 0x0800
    //   | b[2*i + 1]          ghép byte thấp vào 8 bit dưới:   0x0800 | 0x00 = 0x0800 = 2048
    //   (short)(...)          hiểu 16 bit đó là số CÓ dấu. Chip dùng bit cao nhất làm dấu: 0xF000 = -4096.
    //                         Thiếu (short) thì 0xF000 thành 61440, sai hoàn toàn
    //   / m->lsb_per_g        đổi ra g: 2048 / 4096 = 0.5 g;  -4096 / 4096 = -1 g
    for (int i = 0; i < 3; i++) acc_g[i] = (short)((b[2 * i] << 8) | b[2 * i + 1]) / m->lsb_per_g;
    //ví dụ ax thì ghép 2 byte cao thấp / 4096 để ra g 
    return 0;
}

/* ---------------- luồng 100 Hz ---------------- */

/*
 * sample_loop – đọc mẫu và chạy detector tới khi có lệnh dừng, hoặc IMU hỏng liên tục 1 s (lỏng dây)
 *
 * Input : t   = struct của phần IMU (xem t->stop để biết lúc dừng, dùng t->ec để báo sự kiện)
 *         imu = chip đã mở
 *         d   = bộ phát hiện sự kiện (detector.c). Truyền con trỏ để detector nhớ trạng thái qua các lần gọi,
 *               và còn nhớ cả khi sample_loop thoát rồi chạy lại (vì biến d nằm trong run())
 * Output: không có. Kết quả là các lần gọi eventclip_trigger(). Hàm trả về khi: có lệnh dừng, hoặc 1 s toàn lỗi
 * Ai gọi: run()
 *
 * GIỮ NHỊP ĐÚNG 100 Hz: không dùng "ngủ 10 ms" sau mỗi mẫu, vì thời gian đọc + xử lý (vài trăm µs) sẽ cộng thêm,
 * nhịp chậm dần (10.3 ms, 10.3 ms...). Thay vào đó tính trước MỐC TUYỆT ĐỐI của mẫu kế tiếp
 * (next = next + 10 ms) rồi ngủ tới đúng mốc đó: xử lý lâu hay nhanh thì mốc vẫn cách đều 10 ms.
 */
static void sample_loop(imu_task_t *t, imu_t *imu, detector_t *d)
{
    const double period = 1.0 / d->p.rate_hz; // 1 / 100 = 0.01 s giữa 2 mẫu. rate_hz lấy từ config ([imu] rate_hz)
    double next = mono_now(); // mốc của mẫu kế tiếp, tính bằng giờ mono (giây, chỉ tăng, không bị chỉnh giờ làm nhảy)
    int bad = 0; /* số lần đọc hỏng liên tiếp */
    // dừng khi: có lệnh stop, HOẶC hỏng liên tiếp đủ 1 s (bad * 0.01 >= 1.0, tức 100 lần liền)
    while (!t->stop && bad * period < 1.0) {
        next += period; // mốc mới = mốc cũ + 10 ms
        double now = mono_now();
        // đã trễ hơn 5 mẫu (50 ms, vd máy quá bận): bỏ qua các mẫu lỡ, đặt lại mốc = bây giờ.
        // Nếu không, vòng lặp sẽ chạy liền một loạt không ngủ để "đuổi" cho kịp các mốc cũ
        if (now - next > 5 * period) next = now; /* trễ quá thì bắt nhịp lại */
        mono_sleep_until(next); // ngủ tới đúng mốc next (mốc đã qua thì trả về ngay)
        double a[3];
        
        /* đọc imu, nếu cả 3 trục đúng bằng 0: chip vừa mất điện và đang ngủ, cần khởi động lại */
        // (đang chạy thật thì ít nhất trục đứng luôn có trọng lực khoảng 1 g, không thể cả 3 cùng bằng 0)
        if (imu_read(imu, a) || (a[0] == 0 && a[1] == 0 && a[2] == 0)) { bad++; continue; }
        bad = 0; // mẫu tốt: đếm lại từ đầu, vì chỉ tính lỗi LIÊN TIẾP
        event_t ev; // detector điền vào đây nếu có sự kiện
        unsigned merged = d->merged; // nhớ số "va chạm bị gộp" TRƯỚC khi gọi, để sau đó so xem có tăng không

        // đưa mẫu vào detector. Thời điểm dùng next (mốc đã định) thay vì giờ đọc thật,
        // nên các mẫu cách nhau đúng 0.01 s, đúng như detector giả định khi tính ΔV
        if (detector_update(d, next, a[0], a[1], a[2], &ev)) {
            // trả 1 = sự kiện MỚI (va chạm hoặc phanh gấp). Đây là chỗ phần IMU nối sang phần clip (eventclip.c).
            // Chép các trường cần thiết sang clip_event_t, điền theo thứ tự trường: t, kind, peak_g, dv_kmh
            clip_event_t ce = {ev.t, ev.kind, ev.peak_g, ev.dv_kmh};
            eventclip_trigger(t->ec, &ce); // ghi events.log, đưa vào hàng đợi. Hàm chạy nhanh, không làm trễ nhịp 100 Hz
        } else if (d->merged != merged) { /* va chạm thêm trong lúc COOLDOWN: vẫn báo để kéo dài clip */
            // sau 1 sự kiện, detector vào COOLDOWN và không báo sự kiện mới nữa (để 1 cú va không thành nhiều clip).
            // Nhưng nếu có cú va MỚI trong lúc đó, detector chỉ tăng d->merged. Ta vẫn báo cho eventclip,
            // để nó ghi log và quay thêm phần sau cho cú va thứ 2 (thay vì cắt clip ngay sau cú đầu)
            clip_event_t ce = {next, EVT_CRASH, d->mag, d->dv_kmh}; // d->mag, d->dv_kmh = số đo của chính mẫu này
            eventclip_trigger(t->ec, &ce);
        }
    }
}

/*
 * run – thân của thread IMU: mở chip, chạy sample_loop, chip hỏng thì chờ 5 s rồi mở lại; lặp tới khi tắt
 *
 * Input : arg = địa chỉ struct imu_task_t (biến app.imu trong main.c), do imu_task_start() truyền vào.
 *               Kiểu void * vì pthread_create bắt buộc hàm thread có dạng void *ham(void *)
 * Output: luôn NULL (không ai dùng). Kết quả thật là các sự kiện gửi sang eventclip và cờ t->ok
 * Ai gọi: không gọi trực tiếp; pthread_create() trong imu_task_start() cho nó chạy song song với main
 */
static void *run(void *arg)
{
    imu_task_t *t = arg; // đổi void * về đúng kiểu (C cho gán thẳng, không cần ép kiểu)
    const config_t *c = t->cfg; // tên ngắn cho đỡ viết t->cfg->... nhiều lần
    detector_t d;
    // detector_init đặt NGOÀI vòng while: chỉ chạy 1 lần lúc khởi động.
    // Khi IMU mất rồi nối lại, d vẫn giữ g0 (hướng trọng lực đã đo) -> không phải hiệu chỉnh lại,
    // vì hiệu chỉnh cần để yên mà lúc đó xe có thể đang chạy
    detector_init(&d, &c->det); // &c->det = địa chỉ của trường det (các ngưỡng phát hiện, mục [detector] trong config)
    while (!t->stop) {
        imu_t imu; // biến chip mới cho mỗi lần thử mở
        if (imu_open(&imu, c->imu_bus, c->imu_addr, c->imu_range_g, c->imu_dlpf) == 0) {
            // d.ready = 1 nghĩa là đã hiệu chỉnh xong từ lần trước -> đây là kết nối lại
            if (d.ready) printf("[imu] đã kết nối lại\n"); /* giữ g0 cũ, không hiệu chỉnh lại khi xe đang chạy */
            else printf("[imu] MPU-6050 OK – để thiết bị yên %.0f s để hiệu chỉnh\n", c->det.calib_s);
            t->ok = 1; // web báo IMU "có"
            sample_loop(t, &imu, &d); // chạy ở đây tới khi có lệnh dừng hoặc chip hỏng 1 s
            t->ok = 0; // ra khỏi sample_loop: web báo IMU "không có"
            imu_close(&imu);
        }
        if (t->stop) break; // ra vì lệnh dừng thì thoát luôn, không in lỗi, không chờ
        fprintf(stderr, "[imu] không có IMU – vẫn ghi vòng lặp, không có clip sự kiện; thử lại sau 5 s\n");
        // chờ 5 s nhưng chia thành 50 lần x 100 ms, mỗi lần xem t->stop: tắt chương trình thì chỉ phải chờ
        // tối đa 0.1 s thay vì 5 s
        for (int i = 0; i < 50 && !t->stop; i++) sleep_ms(100);
    }
    return NULL;
}

/*
 * imu_task_start – bật phần IMU: chuẩn bị gói thông tin (t) rồi tạo thread chạy run()
 *
 * Input : t   = địa chỉ struct của phần IMU (&app.imu trong main.c)
 *         cfg = cấu hình (dùng mục [imu] và [detector])
 *         ec  = địa chỉ phần cắt clip (&app.ec), để sample_loop() gọi eventclip_trigger(t->ec, ...)
 * Output: 0 = tạo thread thành công, khác 0 = lỗi. (Không có chip thì xem t->ok, không báo ở đây)
 * Ai gọi: main(), lúc khởi động
 */
int imu_task_start(imu_task_t *t, const config_t *cfg, eventclip_t *ec)
{
    memset(t, 0, sizeof(*t)); // stop = 0, ok = 0
    t->cfg = cfg; // chỉ cất địa chỉ, không chép nội dung
    t->ec = ec;
    // tạo thread mới chạy hàm run. Tham số: nơi cất định danh thread, cài đặt (NULL = mặc định), hàm cần chạy, tham số cho hàm đó
    return pthread_create(&t->th, NULL, run, t);
}

/*
 * imu_task_stop – tắt phần IMU: đặt cờ dừng rồi chờ thread IMU thoát hẳn
 *
 * Input : t = struct đã dùng khi gọi imu_task_start().  Output: không có
 * Ai gọi: main(), lúc tắt chương trình (sau Ctrl+C)
 */
void imu_task_stop(imu_task_t *t)
{
    t->stop = 1; // sample_loop / run thấy cờ này ở vòng kế tiếp (chậm nhất khoảng 0.1 s, hoặc 0.2 s nếu đang ở imu_open)
    pthread_join(t->th, NULL); // chờ hàm run() return. Sau dòng này chắc chắn thread IMU không còn chạy
}
