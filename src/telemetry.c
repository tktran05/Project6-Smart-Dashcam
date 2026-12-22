/* telemetry.c – xem telemetry.h */
#include "telemetry.h"

#include <string.h>

void telemetry_init(telemetry_t *t) //khởi tạo sổ, input = địa chỉ sổ cần tạo;
{
    memset(t, 0, sizeof(*t)); //ghi số 0 vào từng byte
    pthread_mutex_init(&t->lock, NULL); //chuẩn bị khóa, mặc định là NULL
}

void telemetry_add(telemetry_t *t, const telem_t *r) //thêm 1 bản ghi mới vào sổ; input = sổ + địa chỉ bản ghi cần thêm
// ai gọi: thread GPS môix giây 1 lần gps.c.395
{
    pthread_mutex_lock(&t->lock); //chiếm khóa, các thread khác muốn dùng phải chờ
    t->rec[(t->head + t->count) % TELEM_MAX] = *r; //=*r: chép nội dung bản ghi vào ô trống kế tiếp, %600: đưa chỉ số vượt 599 về 0
    if (t->count < TELEM_MAX) t->count++; //tăng ô đếm
    else t->head = (t->head + 1) % TELEM_MAX; /* đầy: đè bản ghi cũ nhất */
    pthread_mutex_unlock(&t->lock); //trả khóa
}

int telemetry_range(telemetry_t *t, double t0, double t1, telem_t *out, int max)
// lấy ra các bản ghi nằm trong 1 khoảng tg, để làm file gpx; input = t0,1: thời điểm đầu,cuối
//ai goị: eventclip.c:142
{
    int n = 0;
    pthread_mutex_lock(&t->lock);
    for (int i = 0; i < t->count && n < max; i++) {
        const telem_t *r = &t->rec[(t->head + i) % TELEM_MAX]; //&t->rec[(head + i) % 600]: chỉ số thật trong mảng, r là con trỏ tới bản ghi đang xét
        if (r->t_mono >= t0 - 1.0 && r->t_mono <= t1) out[n++] = *r; // khoảng thời gian lấy, t0-1 là để lấy ngay trước khi clip bắt đầu vì GPS ghi 1s/1
        //out[n++]=*r: chép bản ghi vào out[n] rồi mới tăng n+1
    }
    pthread_mutex_unlock(&t->lock);
    return n;
}
