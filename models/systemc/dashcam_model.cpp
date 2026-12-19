// ============================================================================
// Smart Dashcam – mô hình SystemC/TLM (mức hệ thống, có thời gian), khớp kiến trúc chương trình dashcam
//
//   ImuSensor --sc_fifo<ImuSample>--> EventDetector --sc_fifo<EventMsg>--> EventClipWriter
//   Camera (30 fps, keyframe/1 s) --push--> RingBuffer (pre_s + 3 s trong RAM)
//                                 --TLM--> SdCard   (segment ghi vòng)
//   EventClipWriter --đọc--> RingBuffer ; --TLM b_transport--> SdCard (clip) ; --> Exporter (MP4 + in chữ)
//   StorageManager: xoay vòng FIFO segment (không khóa – clip sự kiện nằm riêng)
//
// - EventDetector gọi THẲNG src/detector.c (cùng code với thiết bị), ngưỡng đọc từ config/dashcam.ini.
// - EventClipWriter: IDLE -> DUMPING_PRE -> RECORDING_POST -> EXPORTING (giống src/eventclip.c),
//   bắt đầu clip ở keyframe <= t - pre_s, kéo dài khi có sự kiện mới.
// - SdCard: TLM target, ghi tuần tự (một lệnh tại một thời điểm) ~10 MB/s -> có tranh chấp giữa
//   segment ghi vòng và clip sự kiện.
// - Exporter: thời gian xuất lấy từ SỐ ĐO TRÊN PI (copy MP4 ~0.7 s; in chữ 720p chạy đúng tốc độ thật).
//
//   ./dashcam_model [--config ../../config/dashcam.ini] [--csv ../data/imu_real_labeled.csv]
// Kết quả: log, bảng chỉ số, systemc_events.txt, detector_trace.csv, dashcam_trace.vcd (GTKWave).
// ============================================================================
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "config.h"    // src/config.c  (đọc dashcam.ini)
#include "detector.h"  // src/detector.c (thuật toán dùng chung với thiết bị)

using namespace sc_core;
using std::cout;
using std::endl;

// ----------------------------------------------------------------------------
// Thông số: detector/clip/video từ dashcam.ini; còn lại là thông số mô hình (đo trên Pi)
// ----------------------------------------------------------------------------
namespace P {
config_t CFG;
double IMU_HZ = 100, PRE_S = 15, POST_S = 15, FPS = 30, BITRATE = 8e6, BUF_S = 18;
const double SEG_S = 10.0;           // segment 10 s (chế độ demo) cho mô phỏng ngắn
const int MAX_SEGMENTS = 10;         // giữ 10 segment
const double SD_WRITE_BPS = 10e6;    // thẻ microSD ~10 MB/s
const double KEY_RATIO = 4.0;        // keyframe lớn gấp ~4 lần khung thường
const double COPY_MP4_S = 0.7;       // đo trên Pi: ffmpeg -c copy clip 30 s
const double OVERLAY_RT = 1.0;       // đo trên Pi: in chữ 720p với -readrate 1 = 1 x thời lượng clip
double SIM_S = 140.0;
std::string CSV;
}  // namespace P

static std::string f(double x, int prec = 1) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(prec) << x;
    return o.str();
}
static std::string ts() {
    std::ostringstream o;
    o << std::fixed << std::setprecision(3) << std::setw(8) << sc_time_stamp().to_seconds() << " s";
    return o.str();
}
static double now_s() { return sc_time_stamp().to_seconds(); }

static std::vector<std::array<double, 4>> load_csv(const std::string& path) {
    std::vector<std::array<double, 4>> rows;
    std::ifstream in(path);
    if (!in) { std::cerr << "khong mo duoc " << path << endl; std::exit(1); }
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line)) {
        std::array<double, 4> r{};
        std::istringstream ss(line);
        std::string cell;
        int k = 0;
        while (k < 4 && std::getline(ss, cell, ',')) r[k++] = std::stod(cell);
        if (k == 4) rows.push_back(r);
    }
    return rows;
}

// ----------------------------------------------------------------------------
// Kiểu dữ liệu
// ----------------------------------------------------------------------------
struct ImuSample { double t = 0, ax = 0, ay = 0, az = 0; };
std::ostream& operator<<(std::ostream& os, const ImuSample& s) { return os << "IMU@" << s.t; }

struct EventMsg { double t = 0, onset = 0, peak = 0, dv = 0; int kind = 0; };
std::ostream& operator<<(std::ostream& os, const EventMsg& e) { return os << "EV@" << e.t; }

struct Frame { long seq; double t; int bytes; bool key; };

// kịch bản tổng hợp (giống tests trước đây và make_imu_test)
struct Scenario { const char* name; double t0, dur, ax, az; bool should_trigger; };
static const std::vector<Scenario> SCENARIO = {
    {"o ga (dV ~4.8 km/h)",             8.00, 0.15,  0.00, 0.90, false},
    {"go manh 6.7 g / 10 ms",          12.00, 0.01, -6.00, 3.00, false},
    {"phanh nhe ngan (-0.6 g, 200 ms)", 20.0, 0.20, -0.60, 0.00, false},
    {"PHANH GAP (-0.7 g, 1 s)",         30.0, 1.00, -0.70, 0.00, true},
    {"va cham trong cooldown (gop)",    33.0, 0.10, -6.00, 0.00, false},
    {"VA CHAM (6 g, 100 ms)",           75.0, 0.10, -6.00, 0.50, true},
    {"va cham thu 2 (gop)",             80.0, 0.08,  5.00, 0.30, false},
};

// ----------------------------------------------------------------------------
// SdCard: TLM target, phục vụ TUẦN TỰ từng lệnh ghi (mô hình tranh chấp thẻ nhớ)
// ----------------------------------------------------------------------------
SC_MODULE(SdCard) {
    tlm_utils::simple_target_socket<SdCard> socket;   // từ Camera (segment ghi vòng)
    tlm_utils::simple_target_socket<SdCard> socket2;  // từ EventClipWriter (clip sự kiện)
    double bytes_written = 0, busy_until = 0, max_queue_s = 0;
    SC_CTOR(SdCard) : socket("socket"), socket2("socket2") {
        socket.register_b_transport(this, &SdCard::b_transport);
        socket2.register_b_transport(this, &SdCard::b_transport);
    }
    void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
        if (trans.get_command() == tlm::TLM_WRITE_COMMAND) {
            double start = std::max(now_s() + delay.to_seconds(), busy_until);
            double dur = trans.get_data_length() / P::SD_WRITE_BPS;
            max_queue_s = std::max(max_queue_s, start - (now_s() + delay.to_seconds()));
            busy_until = start + dur;
            delay = sc_time(busy_until - now_s(), SC_SEC);
            bytes_written += trans.get_data_length();
        }
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

template <class Socket>
static void tlm_write(Socket& sock, unsigned len) {  // gửi 1 lệnh ghi TLM tới SdCard và chờ xong
    static unsigned char dummy;
    tlm::tlm_generic_payload trans;
    trans.set_command(tlm::TLM_WRITE_COMMAND);
    trans.set_data_ptr(&dummy);
    trans.set_data_length(len);
    trans.set_streaming_width(len);
    sc_time delay = SC_ZERO_TIME;
    sock->b_transport(trans, delay);
    wait(delay);
}

// ----------------------------------------------------------------------------
// RingBuffer: giữ BUF_S giây khung gần nhất (giống src/ringbuf.c)
// ----------------------------------------------------------------------------
SC_MODULE(RingBuffer) {
    std::deque<Frame> q;
    long next_seq = 0;
    double bytes = 0, max_bytes = 0;
    sc_event new_frame;
    sc_signal<double> sig_mb;
    SC_CTOR(RingBuffer) {}
    void push(double t, int b, bool key) {
        q.push_back({next_seq++, t, b, key});
        bytes += b;
        while (!q.empty() && t - q.front().t > P::BUF_S) { bytes -= q.front().bytes; q.pop_front(); }
        max_bytes = std::max(max_bytes, bytes);
        sig_mb.write(bytes / 1e6);
        new_frame.notify(SC_ZERO_TIME);
    }
    long keyframe_before(double t) const {  // keyframe mới nhất có mốc <= t; không có -> keyframe cũ nhất
        long best = -1, oldest = -1;
        for (auto& fr : q) {
            if (!fr.key) continue;
            if (oldest < 0) oldest = fr.seq;
            if (fr.t <= t) best = fr.seq; else break;
        }
        return best >= 0 ? best : oldest;
    }
    std::vector<Frame> from(long seq) const {
        std::vector<Frame> v;
        for (auto& fr : q) if (fr.seq >= seq) v.push_back(fr);
        return v;
    }
};

// ----------------------------------------------------------------------------
// Camera + segment ghi vòng: 30 fps, keyframe mỗi giây, ghi thẻ mỗi giây (1 MB) qua TLM
// ----------------------------------------------------------------------------
SC_MODULE(Camera) {
    RingBuffer* rb = nullptr;
    tlm_utils::simple_initiator_socket<Camera> socket;
    sc_fifo_out<int> seg_out;  // id segment vừa đóng -> StorageManager
    long frames = 0;
    SC_CTOR(Camera) : socket("socket") { SC_THREAD(run); SC_THREAD(writer); }
    void run() {
        const int per_sec = (int)P::FPS;
        const double total = P::BITRATE / 8;  // byte mỗi giây
        const int p_bytes = (int)(total / (per_sec - 1 + P::KEY_RATIO));
        const int i_bytes = (int)(p_bytes * P::KEY_RATIO);
        for (;; ++frames) {
            bool key = frames % per_sec == 0;
            rb->push(now_s(), key ? i_bytes : p_bytes, key);
            wait(1.0 / P::FPS, SC_SEC);
        }
    }
    void writer() {  // ffmpeg segment: ghi 1 s dữ liệu mỗi giây, đóng segment mỗi SEG_S
        for (int s = 1;; ++s) {
            wait(1.0, SC_SEC);
            tlm_write(socket, (unsigned)(P::BITRATE / 8));
            if (s % (int)P::SEG_S == 0) seg_out.write(s / (int)P::SEG_S - 1);
        }
    }
};

// ----------------------------------------------------------------------------
// StorageManager: xoay vòng FIFO (không khóa segment)
// ----------------------------------------------------------------------------
SC_MODULE(StorageManager) {
    sc_fifo_in<int> seg_in;
    std::deque<int> segs;
    int deleted = 0;
    SC_CTOR(StorageManager) { SC_THREAD(run); }
    void run() {
        for (;;) {
            segs.push_back(seg_in.read());
            while ((int)segs.size() > P::MAX_SEGMENTS) {
                cout << ts() << "  [Storage]  xoay vong: xoa seg" << segs.front() << endl;
                segs.pop_front();
                ++deleted;
            }
        }
    }
};

// ----------------------------------------------------------------------------
// ImuSensor: 100 Hz, kịch bản tổng hợp hoặc phát lại CSV ghi trên Pi
// ----------------------------------------------------------------------------
SC_MODULE(ImuSensor) {
    sc_fifo_out<ImuSample> out;
    SC_CTOR(ImuSensor) { SC_THREAD(run); }
    void run() {
        if (!P::CSV.empty()) {
            const auto rows = load_csv(P::CSV);
            const double t0 = rows.empty() ? 0 : rows[0][0];
            for (const auto& r : rows) {
                const double due = r[0] - t0;
                if (due > now_s()) wait(due - now_s(), SC_SEC);
                out.write(ImuSample{r[0], r[1], r[2], r[3]});
            }
            return;
        }
        std::mt19937 rng(42);
        std::normal_distribution<double> noise(0.0, 0.03);
        for (;;) {
            ImuSample s{now_s(), noise(rng), noise(rng), 1.0 + noise(rng)};
            for (const auto& sc : SCENARIO)
                if (s.t >= sc.t0 && s.t < sc.t0 + sc.dur) { s.ax += sc.ax; s.az += sc.az; }
            out.write(s);
            wait(1.0 / P::IMU_HZ, SC_SEC);
        }
    }
};

// ----------------------------------------------------------------------------
// EventDetector: bọc src/detector.c
// ----------------------------------------------------------------------------
SC_MODULE(EventDetector) {
    sc_fifo_in<ImuSample> in;
    sc_fifo_out<EventMsg> out;
    sc_signal<double> sig_dv, sig_long_f;
    sc_signal<int> sig_state;
    detector_t det;
    std::ofstream csv, events_txt;
    SC_CTOR(EventDetector) : csv("detector_trace.csv"), events_txt("systemc_events.txt") {
        csv << "t,mag,dv,long_f,state\n";
        SC_THREAD(run);
    }
    void run() {
        detector_init(&det, &P::CFG.det);
        for (;;) {
            ImuSample s = in.read();
            event_t ev;
            if (detector_update(&det, s.t, s.ax, s.ay, s.az, &ev)) {
                char line[128];
                std::snprintf(line, sizeof line, "EVENT t=%.2f kind=%s onset=%.2f peak=%.3f dv=%.2f", ev.t,
                              event_kind_name(ev.kind), ev.onset, ev.peak_g, ev.dv_kmh);
                events_txt << line << "\n";
                cout << ts() << "  [Detector] >>> SU KIEN " << event_kind_name(ev.kind) << ", dV = " << f(ev.dv_kmh)
                     << " km/h, tre = " << f((ev.t - ev.onset) * 1000, 0) << " ms" << endl;
                out.write(EventMsg{now_s(), ev.onset, ev.peak_g, ev.dv_kmh, (int)ev.kind});
            }
            sig_dv.write(det.dv_kmh);
            sig_long_f.write(det.long_f);
            sig_state.write(det.state);
            csv << s.t << "," << det.mag << "," << det.dv_kmh << "," << det.long_f << "," << det.state << "\n";
        }
    }
};

// ----------------------------------------------------------------------------
// EventClipWriter: máy trạng thái của src/eventclip.c + Exporter
// ----------------------------------------------------------------------------
enum ClipState { C_IDLE = 0, C_DUMPING_PRE = 1, C_RECORDING_POST = 2, C_EXPORTING = 3 };
static const char* cname(int s) {
    static const char* n[] = {"IDLE", "DUMPING_PRE", "RECORDING_POST", "EXPORTING"};
    return n[s];
}

SC_MODULE(EventClipWriter) {
    sc_fifo_in<EventMsg> in;
    RingBuffer* rb = nullptr;
    tlm_utils::simple_initiator_socket<EventClipWriter> socket;
    sc_signal<int> sig_state;
    struct Result { double t_event, pre_s, post_s, h264_done, mp4_done, mp4_overlay_done; int merged, frames; };
    std::vector<Result> results;
    SC_CTOR(EventClipWriter) : socket("socket") { SC_THREAD(run); }

    void go(int s) {
        if (sig_state.read() != s) cout << ts() << "  [ClipWriter] " << cname(sig_state.read()) << " -> " << cname(s) << endl;
        sig_state.write(s);
    }
    void write(unsigned bytes) {
        tlm_write(socket, bytes);
    }
    void run() {
        sig_state.write(C_IDLE);
        for (;;) {
            EventMsg e = in.read();
            Result r{e.t, 0, 0, 0, 0, 0, 0, 0};
            double t_end = e.t + P::POST_S;
            // DUMPING_PRE: ghi ngay các khung đã đệm từ keyframe <= t - pre
            go(C_DUMPING_PRE);
            long k = rb->keyframe_before(e.t - P::PRE_S);
            auto pre = rb->from(k);
            double first_t = pre.empty() ? e.t : pre.front().t, last_t = first_t;
            unsigned bytes = 0;
            for (auto& fr : pre) bytes += fr.bytes;
            long next = pre.empty() ? rb->next_seq : pre.back().seq + 1;
            r.frames = (int)pre.size();
            write(bytes);
            // RECORDING_POST: ghi tiếp khung mới đến t_end, sự kiện mới -> kéo dài
            go(C_RECORDING_POST);
            for (bool done = false; !done;) {
                wait(rb->new_frame);
                EventMsg e2;
                while (in.nb_read(e2)) { t_end = std::max(t_end, e2.t + P::POST_S); ++r.merged; }
                for (auto& fr : rb->from(next)) {
                    write((unsigned)fr.bytes);
                    next = fr.seq + 1;
                    last_t = fr.t;
                    ++r.frames;
                    if (fr.t >= t_end) { done = true; break; }
                }
            }
            r.pre_s = e.t - first_t;
            r.post_s = last_t - e.t;
            r.h264_done = now_s();
            // EXPORTING: copy MP4 (xem được ngay) rồi in chữ (chạy đúng tốc độ thật)
            go(C_EXPORTING);
            wait(P::COPY_MP4_S, SC_SEC);
            r.mp4_done = now_s();
            wait((last_t - first_t) * P::OVERLAY_RT, SC_SEC);
            r.mp4_overlay_done = now_s();
            results.push_back(r);
            cout << ts() << "  [ClipWriter] clip xong: truoc " << f(r.pre_s, 2) << " s, sau " << f(r.post_s, 2)
                 << " s, gop " << r.merged << ", MP4 sau " << f(r.mp4_done - r.t_event) << " s, co chu sau "
                 << f(r.mp4_overlay_done - r.t_event) << " s" << endl;
            go(C_IDLE);
        }
    }
};

// ----------------------------------------------------------------------------
int sc_main(int argc, char* argv[]) {
    std::string cfg_path = "../../config/dashcam.ini";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--config" && i + 1 < argc) cfg_path = argv[++i];
        else if (a == "--csv" && i + 1 < argc) P::CSV = argv[++i];
        else { std::cerr << "dung: dashcam_model [--config dashcam.ini] [--csv imu.csv]" << endl; return 2; }
    }
    config_defaults(&P::CFG);
    if (config_load(&P::CFG, cfg_path.c_str()) != 0) return 1;
    P::IMU_HZ = P::CFG.det.rate_hz;
    P::PRE_S = P::CFG.pre_s;
    P::POST_S = P::CFG.post_s;
    P::FPS = P::CFG.fps;
    P::BITRATE = P::CFG.bitrate;
    P::BUF_S = P::PRE_S + 3.0;
    if (!P::CSV.empty()) {
        const auto rows = load_csv(P::CSV);
        if (rows.empty()) { std::cerr << "CSV rong" << endl; return 1; }
        P::SIM_S = rows.back()[0] - rows.front()[0] + P::POST_S + 60;
    }
    cout << "Cau hinh: " << cfg_path << "  (crash dV >= " << f(P::CFG.det.crash_dv_kmh) << " km/h / "
         << f(P::CFG.det.crash_window_s * 1000, 0) << " ms, brake < " << f(P::CFG.det.brake_g, 2) << " g trong >= "
         << f(P::CFG.det.brake_min_s * 1000, 0) << " ms, bo dem " << f(P::BUF_S, 0) << " s)" << endl;

    sc_fifo<ImuSample> imu_fifo(16);
    sc_fifo<EventMsg> ev_fifo(8);
    sc_fifo<int> seg_fifo(4);

    ImuSensor imu("imu");
    EventDetector det("detector");
    RingBuffer rb("ringbuffer");
    Camera cam("camera");
    StorageManager sto("storage");
    EventClipWriter ecw("clipwriter");
    SdCard sd("sdcard");

    imu.out(imu_fifo);
    det.in(imu_fifo);
    det.out(ev_fifo);
    ecw.in(ev_fifo);
    cam.rb = &rb;
    ecw.rb = &rb;
    cam.seg_out(seg_fifo);
    sto.seg_in(seg_fifo);
    // hai initiator cùng ghi vào MỘT thẻ nhớ; SdCard phục vụ tuần tự -> mô hình tranh chấp
    cam.socket.bind(sd.socket);
    ecw.socket.bind(sd.socket2);

    sc_trace_file* tf = sc_create_vcd_trace_file("dashcam_trace");
    tf->set_time_unit(1, SC_PS);  // = độ phân giải mô phỏng (khung 1/30 s không chia hết cho ms/us)
    sc_trace(tf, det.sig_dv, "delta_v_150ms_kmh");
    sc_trace(tf, det.sig_long_f, "a_long_filtered_g");
    sc_trace(tf, det.sig_state, "detector_state");
    sc_trace(tf, ecw.sig_state, "clip_state");
    sc_trace(tf, rb.sig_mb, "ringbuffer_MB");

    int expected = 0;
    if (P::CSV.empty()) {
        cout << "=== Kich ban ===" << endl;
        for (auto& s : SCENARIO) {
            cout << "  t=" << std::setw(5) << s.t0 << " s  " << std::left << std::setw(34) << s.name << std::right
                 << (s.should_trigger ? "-> phai bao su kien" : "-> KHONG duoc bao") << endl;
            expected += s.should_trigger;
        }
    } else {
        cout << "=== Du lieu that: " << P::CSV << " ===" << endl;
    }
    cout << "=== Mo phong " << f(P::SIM_S) << " s ===" << endl;
    sc_start(P::SIM_S, SC_SEC);
    sc_close_vcd_trace_file(tf);

    const int events = (int)det.det.events;
    cout << "\n=== Ket qua ===" << endl;
    cout << "  Su kien phat hien        : " << events;
    if (P::CSV.empty()) cout << " (mong doi " << expected << ", bao nham " << std::max(0, events - expected) << ")";
    cout << ", gop " << det.det.merged << endl;
    cout << "  Khung camera             : " << cam.frames << " (" << f(cam.frames / P::SIM_S) << " khung/s)" << endl;
    cout << "  Bo dem vong lon nhat     : " << f(rb.max_bytes / 1e6) << " MB (" << f(P::BUF_S, 0) << " s)" << endl;
    cout << "  Segment xoa (xoay vong)  : " << sto.deleted << ", con lai " << sto.segs.size() << endl;
    cout << "  The nho: ghi " << f(sd.bytes_written / 1e6) << " MB, cho lau nhat " << f(sd.max_queue_s * 1000, 0)
         << " ms" << endl;
    for (size_t i = 0; i < ecw.results.size(); ++i) {
        auto& r = ecw.results[i];
        cout << "  Clip #" << i + 1 << ": su kien t=" << f(r.t_event, 2) << " s, truoc " << f(r.pre_s, 2) << " s (lech "
             << f(r.pre_s - P::PRE_S, 2) << " s do keyframe), sau " << f(r.post_s, 2) << " s, gop " << r.merged
             << ", " << r.frames << " khung" << endl;
        cout << "          .h264 xong +" << f(r.h264_done - r.t_event) << " s, MP4 +" << f(r.mp4_done - r.t_event)
             << " s, MP4 co chu +" << f(r.mp4_overlay_done - r.t_event) << " s" << endl;
    }
    cout << "  File: systemc_events.txt, detector_trace.csv, dashcam_trace.vcd" << endl;
    return 0;
}
