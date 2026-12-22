#!/usr/bin/env python3
"""
imu_log.py – ghi toàn bộ dữ liệu IMU ra CSV, chạy SONG SONG với dashcam; và vẽ lại đồ thị.

  Ghi (trên Pi):      python3 scripts/imu_log.py & ./dashcam
                      dashcam tắt thì script tự dừng theo.
  Vẽ  (trên laptop):  python3 scripts/imu_log.py ve imu_....csv [HH:MM:SS [số giây]]

Script chỉ ĐỌC cảm biến, không ghi thanh ghi nào; mỗi lần đọc là một giao dịch I²C trọn vẹn
(I2C_RDWR) nên không xen ngang lệnh đọc của dashcam.

Các cột:
  time              giờ thực
  t_mono            đồng hồ nội bộ (giây), cùng hệ với dashcam
  ax ay az          gia tốc đo được, gồm cả trọng lực (g)
  gx gy gz          tốc độ xoay (độ/giây)
  a_long            gia tốc dọc xe, đã trừ trọng lực (g): âm = phanh, dương = tăng tốc
  long_f            a_long đã lọc, là số detector đem so với brake_g
IMU không trả lời: các cột số để trống.
"""
import configparser
import csv
import ctypes
import fcntl
import math
import os
import signal
import sys
import time
from datetime import datetime

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER = ["time", "t_mono", "ax", "ay", "az", "gx", "gy", "gz", "a_long", "long_f"]


def load_config():
    ini = configparser.ConfigParser(inline_comment_prefixes=(";",), interpolation=None)
    with open(os.path.join(ROOT, "config", "dashcam.ini"), encoding="utf-8") as f:
        ini.read_file(f)
    return ini


class I2cMsg(ctypes.Structure):
    _fields_ = [("addr", ctypes.c_uint16), ("flags", ctypes.c_uint16), ("len", ctypes.c_uint16),
                ("buf", ctypes.POINTER(ctypes.c_uint8))]


class I2cRdwr(ctypes.Structure):
    _fields_ = [("msgs", ctypes.POINTER(I2cMsg)), ("nmsgs", ctypes.c_uint32)]


class Imu:
    I2C_RDWR, I2C_M_RD = 0x0707, 1

    def __init__(self, bus, addr):
        self.fd, self.addr = os.open(f"/dev/i2c-{bus}", os.O_RDWR), addr

    def read_reg(self, reg, n):
        """đọc n byte từ thanh ghi reg trong một giao dịch, giống rd() trong imu.c"""
        out, buf = (ctypes.c_uint8 * 1)(reg), (ctypes.c_uint8 * n)()
        p8 = ctypes.POINTER(ctypes.c_uint8)
        msgs = (I2cMsg * 2)(I2cMsg(self.addr, 0, 1, ctypes.cast(out, p8)),
                            I2cMsg(self.addr, self.I2C_M_RD, n, ctypes.cast(buf, p8)))
        fcntl.ioctl(self.fd, self.I2C_RDWR, I2cRdwr(msgs, 2))
        return bytes(buf)

    def scale(self):
        """dải đo dashcam đã cài: (đơn vị thô mỗi g, đơn vị thô mỗi độ/giây); None nếu chip đang ngủ"""
        if self.read_reg(0x6B, 1)[0] & 0x40:
            return None
        gyro, acc = self.read_reg(0x1B, 2)
        return 16384 >> (acc >> 3 & 3), 131.0 / (1 << (gyro >> 3 & 3))

    def sample(self, scale):
        b = self.read_reg(0x3B, 14)  # ax ay az, nhiệt độ, gx gy gz
        v = [int.from_bytes(b[i:i + 2], "big", signed=True) for i in range(0, 14, 2)]
        if not any(v[:3]):
            raise OSError("IMU trả toàn số 0 (mất điện?)")
        return [x / scale[0] for x in v[:3]], [x / scale[1] for x in v[4:]]


def norm(v):
    return math.sqrt(sum(x * x for x in v))


class Longitudinal:
    """tính a_long, long_f đúng như bước 1–3 của detector.c"""

    def __init__(self, ini):
        d = ini["detector"]
        rate = ini.getfloat("imu", "rate_hz")
        self.target = max(1, round(ini.getfloat("imu", "calib_s") * rate))
        self.axis, self.sign = "xyz".index(d["long_axis"].lower()), -1 if d.getint("long_sign") < 0 else 1
        self.still, self.alpha = d.getfloat("still_g"), d.getfloat("lpf_alpha")
        tau = d.getfloat("gravity_tau_s")
        self.beta = 1 / (tau * rate) if tau > 0 else 0
        self.n, self.sum, self.prev, self.long_f = 0, [0.0] * 3, None, 0.0

    def update(self, a):
        if self.n < self.target:
            self.n += 1
            self.sum = [s + x for s, x in zip(self.sum, a)]
            self.g0 = [s / self.n for s in self.sum]
            self.g0_mag, self.prev = norm(self.g0), a
            return 0.0, 0.0
        step = [x - y for x, y in zip(a, self.prev)]
        if abs(norm(a) - self.g0_mag) < self.still and norm(step) < self.still:
            self.g0 = [g + self.beta * (x - g) for g, x in zip(self.g0, a)]
        self.prev = a
        a_long = self.sign * (a[self.axis] - self.g0[self.axis])
        self.long_f += self.alpha * (a_long - self.long_f)
        return a_long, self.long_f


def find_dashcam():
    for p in os.listdir("/proc"):
        if p.isdigit() and is_dashcam(p):
            return p
    return None


def is_dashcam(pid):
    try:
        with open(f"/proc/{pid}/comm") as f:
            return f.read().strip() == "dashcam"
    except OSError:
        return False


def record():
    stop = []
    for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(s, lambda *_: stop.append(1))
    ini = load_config()
    period = 1 / ini.getfloat("imu", "rate_hz")
    brake_g = ini.getfloat("detector", "brake_g")
    imu = Imu(ini.getint("imu", "bus"), int(ini["imu"]["addr"], 0))

    # dashcam là bên cài đặt chip: chờ nó khởi động và cài xong rồi mới đọc
    pid = None
    while not stop and not pid:
        pid = find_dashcam()
        if not pid:
            time.sleep(0.2)
    time.sleep(0.5)

    folder = os.path.join(ini["recording"]["data_dir"], "imu")
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, datetime.now().strftime("imu_%Y%m%d_%H%M%S.csv"))
    lon, scale, bad, rows, low = Longitudinal(ini), None, 0, 0, 0.0
    with open(path, "w", newline="") as f:
        out = csv.writer(f)
        out.writerow(HEADER)
        print(f"[imu_log] đang ghi {path}", flush=True)
        start = nxt = time.monotonic()
        tick = 0
        while not stop:
            nxt += period
            now = time.monotonic()
            if now - nxt > 5 * period:
                nxt = now
            time.sleep(max(0, nxt - now))
            t = time.monotonic()
            stamp = datetime.now().isoformat(sep=" ", timespec="milliseconds")
            try:
                if scale is None:
                    scale = imu.scale()
                if scale is None:
                    raise OSError("IMU đang ngủ")
                acc, gyro = imu.sample(scale)
                a_long, long_f = lon.update(acc)
                low = min(low, long_f)
                out.writerow([stamp, f"{t:.3f}"] + [f"{x:.4f}" for x in acc] + [f"{x:.1f}" for x in gyro]
                             + [f"{a_long:.4f}", f"{long_f:.4f}"])
                rows += 1
            except OSError:  # lỏng dây / mất điện: ghi dòng trống rồi thử lại
                scale, bad = None, bad + 1
                out.writerow([stamp, f"{t:.3f}"] + [""] * 8)
            tick += 1
            if tick % 100 == 0:  # khoảng mỗi giây: đẩy ra file, xem dashcam còn chạy không
                f.flush()
                if not is_dashcam(pid):
                    break
        dur = time.monotonic() - start
    print(f"[imu_log] đã dừng: {rows} mẫu trong {dur:.0f} s ({rows / dur:.1f} mẫu/s), {bad} lần đọc lỗi, "
          f"phanh mạnh nhất {low:.2f} g (ngưỡng {brake_g:.2f} g)\n[imu_log] file: {path}", flush=True)


def plot(path, center=None, span=20.0):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.dates as mdates
    import matplotlib.pyplot as plt

    brake_g = load_config().getfloat("detector", "brake_g")
    with open(path, newline="") as f:
        rows = [r for r in csv.DictReader(f) if r["long_f"]]
    if center:
        mid = datetime.combine(datetime.fromisoformat(rows[0]["time"]).date(),
                               datetime.strptime(center, "%H:%M:%S").time())
        rows = [r for r in rows if abs((datetime.fromisoformat(r["time"]) - mid).total_seconds()) <= span / 2]
    if not rows:
        sys.exit("không có dữ liệu trong khoảng này")
    t = [datetime.fromisoformat(r["time"]) for r in rows]

    def col(name):
        return [float(r[name]) for r in rows]

    fig, (a1, a2) = plt.subplots(2, 1, figsize=(14, 8), sharex=True)
    long_f = col("long_f")
    a1.plot(t, col("a_long"), color="#b8c4d0", lw=0.8, label="a_long (chưa lọc)")
    a1.plot(t, long_f, color="#1f5fa8", lw=1.6, label="long_f (đã lọc)")
    a1.axhline(brake_g, color="#c62828", ls="--", lw=1.2, label=f"ngưỡng phanh {brake_g} g")
    a1.set_ylabel("Gia tốc dọc xe (g)\nâm = phanh")
    for name, color in (("ax", "#1f5fa8"), ("ay", "#e08a1e"), ("az", "#3d8f5f")):
        a2.plot(t, col(name), color=color, lw=0.8, label=name)
    a2.set_ylabel("Số đo 3 trục, gồm trọng lực (g)")
    a2.xaxis.set_major_formatter(mdates.DateFormatter("%H:%M:%S"))
    for a in (a1, a2):
        a.grid(alpha=0.3)
        a.legend(loc="upper right")
    fig.suptitle(os.path.basename(path))
    fig.tight_layout()
    png = os.path.splitext(path)[0] + (f"_{center.replace(':', '')}" if center else "") + ".png"
    fig.savefig(png, dpi=110)

    print("Các lần phanh mạnh nhất (long_f):")
    order, used = sorted(range(len(rows)), key=long_f.__getitem__), []
    for i in order:
        if all(abs((t[i] - t[j]).total_seconds()) > 5 for j in used):
            used.append(i)
            print(f"  {t[i]:%H:%M:%S}  {long_f[i]:.2f} g")
            if len(used) == 10:
                break
    print("Đồ thị:", png)


if __name__ == "__main__":
    if len(sys.argv) == 1:
        record()
    elif sys.argv[1] == "ve" and 3 <= len(sys.argv) <= 5:
        plot(sys.argv[2], *sys.argv[3:4], **({"span": float(sys.argv[4])} if len(sys.argv) == 5 else {}))
    else:
        sys.exit(__doc__)
