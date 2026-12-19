// Smart Dashcam – clip browser. Gọi /api/status, /api/events, /api/segments mỗi 3 s (không tải lại cả trang).
const $ = (id) => document.getElementById(id);
const KIND = { crash: "Va chạm", brake: "Phanh gấp" };
let segSeconds = 60;
let playing = "";                 // tên đang phát (để tô sáng dòng)
const lastKey = { events: "", segs: "" };

async function getJSON(url) {
  const r = await fetch(url, { cache: "no-store" });
  if (!r.ok) throw new Error(url + " " + r.status);
  return r.json();
}

function setStat(id, value, cls, detail) {
  const v = $(id);
  v.textContent = value;
  v.className = "v" + (cls ? " " + cls : "");
  $(id + "-d").textContent = detail || "";
}

// "seg_20261216_214109" / "evt_20261216_214103_crash" -> Date
function nameToDate(name) {
  const m = name.match(/_(\d{4})(\d{2})(\d{2})_(\d{2})(\d{2})(\d{2})/);
  return m ? new Date(+m[1], +m[2] - 1, +m[3], +m[4], +m[5], +m[6]) : null;
}
const pad = (n) => String(n).padStart(2, "0");
const hms = (d) => `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
const dayLabel = (d) => `${pad(d.getDate())}/${pad(d.getMonth() + 1)}/${d.getFullYear()}`;
// tên file -> "dd/mm/yyyy hh:mm:ss" (tên lạ thì giữ nguyên)
function nameToText(name) {
  const d = nameToDate(name);
  return d ? `${dayLabel(d)} ${hms(d)}` : name;
}

/* ---------------- trạng thái ---------------- */
async function refreshStatus() {
  try {
    const s = await getJSON("/api/status");
    segSeconds = s.segment_s || 60;
    $("h-seg").textContent = segSeconds;
    $("h-pre").textContent = s.pre_s;
    $("h-post").textContent = s.post_s;
    $("rec-dot").className = "rec" + (s.recording ? " on" : "");
    $("badge-demo").classList.toggle("hidden", !s.demo_mode);
    $("badge-replay").classList.toggle("hidden", !s.gps_replay);
    $("clock").textContent = s.time.slice(11, 19);

    setStat("s-rec", s.recording ? "Đang ghi" : "Dừng", s.recording ? "ok" : "bad",
            `${s.fps.toFixed(1)} khung/s` + (s.restarts ? ` · khởi động lại ${s.restarts}` : ""));
    setStat("s-imu", s.imu ? "Hoạt động" : "Không có", s.imu ? "ok" : "bad",
            s.clip_state === "IDLE" ? `${s.events} sự kiện · ${s.clips} clip` : "đang ghi clip…");
    if (!s.gps) setStat("s-gps", "Không có", "bad", "");
    else if (s.gps_fix) setStat("s-gps", `${s.speed_kmh.toFixed(0)} km/h`, "ok", `${s.gps_sats} vệ tinh · ${s.lat.toFixed(4)}, ${s.lon.toFixed(4)}`);
    else setStat("s-gps", "Chưa định vị", "warn", `${s.gps_sats} vệ tinh`);
    setStat("s-sd", `${s.free_percent.toFixed(0)} % trống`, s.free_percent > 20 ? "ok" : s.free_percent > 10 ? "warn" : "bad",
            `${s.segments} đoạn · ${(s.loop_mb / 1000).toFixed(1)} GB`);
    setStat("s-clk", s.clock_synced ? "Internet" : "RTC", "ok",
            s.rtc_temp_c > -50 ? `hộp ${s.rtc_temp_c.toFixed(0)} °C` : "");
    const hot = s.cpu_temp_c >= 80, warm = s.cpu_temp_c >= 70;      // Pi 4 tự giảm xung từ 80 °C
    setStat("s-cpu", s.cpu_temp_c > -50 ? `${s.cpu_temp_c.toFixed(0)} °C` : "–", hot ? "bad" : warm ? "warn" : "ok",
            `dùng ${s.cpu_percent.toFixed(0)} % CPU`);
    $("foot").textContent = `Va chạm: ΔV ≥ ${s.crash_dv_kmh} km/h trong 150 ms (EDR, 49 CFR 563) · ` +
      `Phanh gấp: ≥ 0.45 g trong 300 ms · H.264 ${s.height}p30 · Clip ${s.pre_s} s + ${s.post_s} s`;
  } catch (e) {
    $("rec-dot").className = "rec";
    setStat("s-rec", "Mất kết nối", "bad", "");
  }
}

/* ---------------- clip sự kiện ---------------- */
async function refreshEvents() {
  try {
    const ev = await getJSON("/api/events");
    const key = JSON.stringify(ev);
    if (key === lastKey.events) return;      // không đổi -> không vẽ lại
    lastKey.events = key;
    $("n-events").textContent = ev.length;
    const ul = $("events");
    if (!ev.length) { ul.innerHTML = `<li class="empty">Chưa có clip. Khi có va chạm hoặc phanh gấp, clip sẽ hiện ở đây.</li>`; return; }
    ul.innerHTML = ev.map((e) => {
      const metrics = e.kind === "crash" ? `<span>đỉnh ${e.peak_g.toFixed(1)} g</span><span>ΔV ${e.dv_kmh.toFixed(1)} km/h</span>`
        : `<span>giảm tốc ${Math.abs(e.peak_g).toFixed(2)} g</span>`;
      return `<li class="row${playing === e.name ? " playing" : ""}" data-name="${e.name}">
        <div class="main">
          <div class="title"><span class="tag ${e.kind}">${KIND[e.kind] || e.kind}</span>${nameToText(e.name)}</div>
          <div class="meta">${metrics}<span>${(e.pre_s + e.post_s).toFixed(0)} s (${e.pre_s.toFixed(0)} trước / ${e.post_s.toFixed(0)} sau)</span>${e.merged ? `<span>gộp ${e.merged} sự kiện</span>` : ""}</div>
        </div>
        <div class="actions">
          <button class="btn primary" data-play-event="${e.name}" data-kind="${e.kind}">Xem</button>
          <a class="btn" href="/events/${e.name}.mp4" download>Tải</a>
          ${e.gpx ? `<a class="btn" href="/events/${e.name}.gpx" download title="Đường đi GPS">GPX</a>` : ""}
        </div></li>`;
    }).join("");
  } catch (e) { /* thử lại lần sau */ }
}

/* ---------------- ghi vòng lặp ---------------- */
async function refreshSegments() {
  try {
    const seg = await getJSON("/api/segments");
    const key = JSON.stringify(seg) + playing;
    if (key === lastKey.segs) return;
    lastKey.segs = key;
    $("n-loop").textContent = seg.length;
    const ul = $("segments");
    if (!seg.length) { ul.innerHTML = `<li class="empty">Chưa có đoạn ghi.</li>`; return; }
    let html = "", lastDay = "";
    seg.forEach((s, i) => {
      const name = s.name.replace(/\.ts$/, "");
      const d = nameToDate(name);
      const day = d ? dayLabel(d) : "";
      if (day !== lastDay) { html += `<li class="day">${day}</li>`; lastDay = day; }
      const end = d ? new Date(d.getTime() + segSeconds * 1000) : null;
      const live = i === 0;                  // đoạn mới nhất đang được ghi
      html += `<li class="row${playing === name ? " playing" : ""}">
        <div class="main">
          <div class="title">${d ? `${hms(d)} – ${hms(end)}` : name}${live ? `<span class="tag live">đang ghi</span>` : ""}</div>
          <div class="meta"><span>${s.mb.toFixed(1)} MB</span><span>${segSeconds} s</span></div>
        </div>
        <div class="actions">
          <button class="btn primary" data-play-seg="${name}" ${live ? "disabled" : ""}>Xem</button>
          <a class="btn${live ? " hidden" : ""}" href="/loop/${s.name}" download>Tải .ts</a>
        </div></li>`;
    });
    ul.innerHTML = html;
  } catch (e) { /* thử lại lần sau */ }
}

/* ---------------- trình phát ---------------- */
function play(src, name, title, meta) {
  playing = name;
  $("p-title").textContent = title;
  $("p-meta").textContent = meta;
  $("p-loading").textContent = "Đang chuẩn bị video…";
  $("p-loading").classList.remove("hidden");
  const v = $("video");
  v.src = src;
  v.play().catch(() => {});
  $("player").classList.remove("hidden");
  window.scrollTo({ top: $("player").offsetTop - 70, behavior: "smooth" });
  redrawLists();
}

// vẽ lại 2 danh sách để tô sáng dòng đang phát
function redrawLists() {
  lastKey.events = lastKey.segs = "";
  refreshEvents(); refreshSegments();
}

$("video").addEventListener("loadeddata", () => $("p-loading").classList.add("hidden"));
$("video").addEventListener("error", () => { $("p-loading").textContent = "Không phát được video."; });
$("p-close").onclick = () => {
  const v = $("video");
  v.pause(); v.removeAttribute("src"); v.load();
  $("player").classList.add("hidden");
  playing = "";
  redrawLists();
};

document.addEventListener("click", (ev) => {
  const t = ev.target.closest("[data-play-event],[data-play-seg],.tab");   // bấm vào chữ con cũng tính
  if (!t) return;
  if (t.dataset.playEvent) {
    const n = t.dataset.playEvent;
    play(`/events/${n}.mp4`, n, `${KIND[t.dataset.kind] || "Sự kiện"} – ${nameToText(n)}`, "Clip sự kiện");
  } else if (t.dataset.playSeg) {
    const n = t.dataset.playSeg;
    play(`/play/${n}.mp4`, n, `Ghi vòng lặp – ${nameToText(n)}`, `Đoạn ${segSeconds} s`);
  } else if (t.classList.contains("tab")) {
    showTab(t.dataset.tab);
  }
});

function showTab(name) {
  document.querySelectorAll(".tab").forEach((b) => b.classList.toggle("active", b.dataset.tab === name));
  $("tab-events").classList.toggle("hidden", name !== "events");
  $("tab-loop").classList.toggle("hidden", name !== "loop");
}
if (location.hash === "#loop") showTab("loop");   // mở thẳng tab ghi vòng lặp: http://.../#loop

function tick() { refreshStatus(); refreshEvents(); refreshSegments(); }
tick();
setInterval(tick, 3000);
