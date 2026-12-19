// Карта кімнати: положення машинки з одометрії + сітка зайнятості з ультразвуку.
//
// Машинка в кожному швидкому пакеті шле останні заміри ультразвуку разом із накопиченим
// номінальним шляхом коліс (esp32_car/odometry.h):  "od":{"n":перший номер,"s":[[F,S,R,мм],...]}
//   F — вперед, S — боком управо, R — розворот за год. стрілкою (шлях колеса), усе в мм.
// Тут ці прирости калібруються (CALIB), інтегруються в положення (x, y, кут) і кожен замір
// «малює» сектор: клітинки до перешкоди вільні, на відстані заміру — зайняті.
//
// Система координат карти: мм, x — праворуч, y — вгору; кут — від осі x проти год. стрілки.
// Машинка стартує в (0, 0) носом угору.

"use strict";
const fs = require("fs");
const path = require("path");

const CELL = 50;                 // мм на клітинку
const SIZE = 400;                // клітинок по кожній осі (20 × 20 м), (0,0) — у центрі
const US_FWD_MM = 80;            // ультразвук попереду центру розвороту
// Конус ультразвуку ~±12°, але відлуння найчастіше від того, що посередині. Тому вільним
// позначаємо ширше (±10°), а зайнятим — лише вузьку середину (±4°): стіни виходять тоншими,
// а з різних боків заміри добудовують їх точками, а не дугами.
const US_HALF_FREE = 10 * Math.PI / 180;
const US_HALF_OCC = 4 * Math.PI / 180;
const US_MIN = 30, US_MAX = 1600;     // далі — надто розмито, не малюємо
const L_FREE = -10, L_OCC = 18, L_MIN = -100, L_MAX = 100;   // лог-шанси ×20 у Int8
const CAM_FWD_MM = 80;           // камера приблизно там само, де ультразвук
const MK_REG_N = 8;              // стільки разів побачити нову мітку, щоб записати її місце на карті
const MK_GAIN = 0.2;             // наскільки за кадр тягнемо положення до того, що каже мітка
const TRAIL_STEP = 40;           // мм між точками сліду
const TRAIL_MAX = 6000;

// Калібрування: множники до шляху, який рахує машинка. Підбираються за записами їзди.
// 2026-12-08: вперед/назад машинка вже рахує точно (модель швидкості в її config.h);
// rotR — за періодом, з яким ультразвук бачить ту саму стіну під час 3+3 обертів на місці.
const CALIB = {
  kF: 1.0,          // вперед/назад
  kS: 0.8,          // боком меканум проковзує (ще не заміряно)
  rotR: 140,        // мм шляху колеса на 1 радіан розвороту
};

function createMapper({ dir, log = () => {} }) {
  const FILE = path.join(dir, "map.json");
  const grid = new Int8Array(SIZE * SIZE);
  const dirty = new Set();
  let pose = { x: 0, y: 0, th: Math.PI / 2 };
  let trail = [[0, 0]];
  let trailSent = 0;
  const calib = CALIB;          // з коду, не з map.json: інакше нове калібрування не діяло б
  let bbox = null;                 // [x0, y0, x1, y1] клітинок, яких торкались
  let last = null;                 // { n, f, s, r } — останній оброблений замір
  let lastMapped = null;           // { x, y, th, mm } — після якого малювали
  let lastUs = null;               // { x, y, th, mm } — останній замір для показу променя
  let changed = false, savedAt = 0;
  let stats = { samples: 0, lost: 0, resets: 0, fixes: 0, jumps: 0 };
  let markers = {};                // id -> { x, y, a, n, fixed, sx, sy, ss, sc, rej, seen }
  let usAt = 0;
  let turned = 0;                  // сумарний розворот, рад (для режиму огляду)

  // ---------- збереження ----------
  try {
    const m = JSON.parse(fs.readFileSync(FILE, "utf8"));
    if (m.size === SIZE && m.cell === CELL) {
      Buffer.from(m.grid, "base64").copy(Buffer.from(grid.buffer));
      pose = m.pose; trail = m.trail || [[pose.x, pose.y]]; bbox = m.bbox; markers = m.markers || {};
      log(`map: loaded ${FILE}`);
    }
  } catch { /* немає карти — починаємо з порожньої */ }

  function save() {
    const m = { size: SIZE, cell: CELL, pose, trail, bbox, calib, markers, grid: Buffer.from(grid.buffer).toString("base64") };
    fs.writeFile(FILE + ".tmp", JSON.stringify(m), err => { if (!err) fs.rename(FILE + ".tmp", FILE, () => {}); });
    changed = false; savedAt = Date.now();
  }
  setInterval(() => { if (changed && Date.now() - savedAt > 10e3) save(); }, 2e3).unref();

  // all: усе з нуля (і мітки, машинка в (0,0)); інакше — лише сітка й слід: мітки лишаються
  // орієнтирами, тож положення не обнуляємо
  function reset(all = true) {
    grid.fill(0); dirty.clear();
    if (all || !Object.values(markers).some(m => m.fixed)) { pose = { x: 0, y: 0, th: Math.PI / 2 }; markers = {}; }
    trail = [[Math.round(pose.x), Math.round(pose.y)]]; trailSent = 0; bbox = null; lastMapped = null; lastUs = null;
    changed = true; save();
    log(all ? "map: reset all" : "map: clear grid");
  }

  // ---------- сітка ----------
  const cellOf = mm => Math.floor(mm / CELL) + SIZE / 2;
  function touch(cx, cy, dl) {
    if (cx < 0 || cy < 0 || cx >= SIZE || cy >= SIZE) return;
    const i = cy * SIZE + cx, v = Math.max(L_MIN, Math.min(L_MAX, grid[i] + dl));
    if (v === grid[i]) return;
    grid[i] = v; dirty.add(i);
    if (!bbox) bbox = [cx, cy, cx, cy];
    else { bbox[0] = Math.min(bbox[0], cx); bbox[1] = Math.min(bbox[1], cy); bbox[2] = Math.max(bbox[2], cx); bbox[3] = Math.max(bbox[3], cy); }
  }

  // Сектор ультразвуку з точки (sx, sy) у напрямку a, відлуння на відстані d
  function castCone(sx, sy, a, d) {
    const r = d + CELL;
    const x0 = cellOf(sx - r), x1 = cellOf(sx + r), y0 = cellOf(sy - r), y1 = cellOf(sy + r);
    for (let cy = y0; cy <= y1; cy++) for (let cx = x0; cx <= x1; cx++) {
      const px = (cx - SIZE / 2 + 0.5) * CELL - sx, py = (cy - SIZE / 2 + 0.5) * CELL - sy;
      const dist = Math.hypot(px, py);
      if (dist > r) continue;
      let da = Math.atan2(py, px) - a;
      da = Math.atan2(Math.sin(da), Math.cos(da));
      const ada = Math.abs(da);
      if (ada > US_HALF_FREE) continue;
      if (dist < d - CELL) touch(cx, cy, L_FREE);
      else if (ada <= US_HALF_OCC && Math.abs(dist - d) <= CELL * 0.75) touch(cx, cy, L_OCC);
    }
  }

  // ---------- одометрія ----------
  function step(dF, dS, dR) {
    const kF = dF * calib.kF, kS = dS * calib.kS, dth = -dR / calib.rotR;   // R — за год. стрілкою
    turned += Math.abs(dth);
    const m = pose.th + dth / 2;
    pose.x += kF * Math.cos(m) + kS * Math.sin(m);   // «управо» = кут − 90°
    pose.y += kF * Math.sin(m) - kS * Math.cos(m);
    pose.th = Math.atan2(Math.sin(pose.th + dth), Math.cos(pose.th + dth));
    const t = trail[trail.length - 1];
    if (Math.hypot(pose.x - t[0], pose.y - t[1]) >= TRAIL_STEP) {
      trail.push([Math.round(pose.x), Math.round(pose.y)]);
      if (trail.length > TRAIL_MAX) { trail.splice(0, trail.length - TRAIL_MAX); trailSent = 0; }
    }
  }

  function sample(f, s, r, mm) {
    if (last) step(f - last.f, s - last.s, r - last.r);
    stats.samples++;
    const sx = pose.x + US_FWD_MM * Math.cos(pose.th), sy = pose.y + US_FWD_MM * Math.sin(pose.th);
    lastUs = { x: sx, y: sy, th: pose.th, mm }; usAt = Date.now();
    if (mm < US_MIN || mm > US_MAX) return;     // 0 — немає відлуння: нічого не знаємо
    // стоїмо і міряємо те саме — не накручувати впевненість без кінця
    const p = lastMapped;
    if (p && Math.hypot(sx - p.x, sy - p.y) < 15 && Math.abs(pose.th - p.th) < 0.03 && Math.abs(mm - p.mm) < 30) return;
    castCone(sx, sy, pose.th, mm);
    lastMapped = { x: sx, y: sy, th: pose.th, mm };
    changed = true;
  }

  // Пакет машинки (car.f) з камери
  function onCarFast(f) {
    const od = f && f.od;
    if (!od || !Array.isArray(od.s)) return;
    od.s.forEach((x, k) => {
      const n = od.n + k;
      if (last && n <= last.n) {
        if (last.n - n < 1000) return;           // уже бачили
        // номер різко менший — машинка перезапустилась, шлях почався з нуля
        stats.resets++; last = null; log("map: car restarted, odometry resync");
      }
      if (last && n > last.n + 1) stats.lost += n - last.n - 1;
      if (!last) { last = { n, f: x[0], s: x[1], r: x[2] }; }
      sample(x[0], x[1], x[2], x[3]);
      last = { n, f: x[0], s: x[1], r: x[2] };
    });
  }

  // ---------- мітки ArUco (aruco.js) ----------
  // g: { id, h, fwd, left, phi } — мітка в системі камери. Нова мітка: MK_REG_N разів записуємо, де
  // вона за поточним положенням, і усереднюємо. Відома мітка: тягнемо положення машинки до того,
  // яке з неї випливає. Дуже інше положення (>45° або >1.2 м) — підозра на помилку; якщо мітка
  // наполягає 10 кадрів поспіль — значить, ми загубились, і стрибаємо туди.
  const wrap = a => Math.atan2(Math.sin(a), Math.cos(a));
  function markersSeen(gs, now = Date.now()) {
    gs.sort((a, b) => (markers[b.id]?.fixed ? 1 : 0) - (markers[a.id]?.fixed ? 1 : 0));
    for (const g of gs) {
      const q = Math.max(0.2, Math.min(1, (g.h - 20) / 40));
      let mk = markers[g.id];
      if (!mk || !mk.fixed) {
        if (g.h < 40) continue;                      // реєструємо лише близькі (до ~1,6 м): поворот мітки точніший
        const cx = pose.x + CAM_FWD_MM * Math.cos(pose.th), cy = pose.y + CAM_FWD_MM * Math.sin(pose.th);
        const c = Math.cos(pose.th), s = Math.sin(pose.th);
        const mx = cx + g.fwd * c - g.left * s, my = cy + g.fwd * s + g.left * c, a = pose.th + g.phi;
        mk = markers[g.id] = mk || { n: 0, sx: 0, sy: 0, ss: 0, sc: 0, fixed: false, rej: 0 };
        mk.n++; mk.sx += mx; mk.sy += my; mk.ss += Math.sin(a); mk.sc += Math.cos(a);
        mk.x = mk.sx / mk.n; mk.y = mk.sy / mk.n; mk.a = Math.atan2(mk.ss, mk.sc); mk.seen = now;
        if (mk.n >= MK_REG_N) { mk.fixed = true; changed = true; log(`map: marker ${g.id} at ${Math.round(mk.x)},${Math.round(mk.y)}`); }
        continue;
      }
      // курс — з повороту мітки (точно зблизька) і з напрямку на неї від поточного положення
      // (точно здалеку, якщо положення не дуже збите); вага повороту росте з розміром мітки в кадрі
      const thYaw = mk.a - g.phi;
      const cx0 = pose.x + CAM_FWD_MM * Math.cos(pose.th), cy0 = pose.y + CAM_FWD_MM * Math.sin(pose.th);
      const thBear = Math.atan2(mk.y - cy0, mk.x - cx0) - g.bearing;
      const wy = Math.max(0, Math.min(1, (g.h - 30) / 50));
      const th = Math.atan2(wy * Math.sin(thYaw) + (1 - wy) * Math.sin(thBear), wy * Math.cos(thYaw) + (1 - wy) * Math.cos(thBear));
      const c = Math.cos(th), s = Math.sin(th);
      const cx = mk.x - (g.fwd * c - g.left * s), cy = mk.y - (g.fwd * s + g.left * c);
      const px = cx - CAM_FWD_MM * c, py = cy - CAM_FWD_MM * s;
      const dth = wrap(th - pose.th), dp = Math.hypot(px - pose.x, py - pose.y);
      mk.seen = now;
      if (Math.abs(dth) > 0.8 || dp > 1200) {
        if (++mk.rej < 10) continue;
        pose = { x: px, y: py, th }; mk.rej = 0; stats.jumps++;
        log(`map: relocalized by marker ${g.id}`);
        continue;
      }
      mk.rej = 0;
      const k = MK_GAIN * q;
      pose.th = wrap(pose.th + k * dth);
      pose.x += k * (px - pose.x); pose.y += k * (py - pose.y);
      stats.fixes++;
    }
  }
  const usNow = () => lastUs && { mm: lastUs.mm, at: usAt };
  const markersOut = () => Object.entries(markers).map(([id, m]) => [+id, Math.round(m.x), Math.round(m.y), +m.a.toFixed(3), m.fixed ? 1 : 0]);

  // ---------- для сторінки ----------
  function full() {
    const b = bbox || [SIZE / 2, SIZE / 2, SIZE / 2, SIZE / 2];
    const w = b[2] - b[0] + 1, h = b[3] - b[1] + 1, part = new Int8Array(w * h);
    for (let y = 0; y < h; y++) part.set(grid.subarray((b[1] + y) * SIZE + b[0], (b[1] + y) * SIZE + b[0] + w), y * w);
    return { map: { full: 1, cell: CELL, size: SIZE, x0: b[0], y0: b[1], w, h,
      cells: Buffer.from(part.buffer).toString("base64"), trail, pose: poseOut(), us: usOut(), calib, mk: markersOut() } };
  }
  const poseOut = () => [Math.round(pose.x), Math.round(pose.y), +pose.th.toFixed(3)];
  const usOut = () => lastUs && [Math.round(lastUs.x), Math.round(lastUs.y), +lastUs.th.toFixed(3), lastUs.mm];

  // Зміни з минулого разу: [індекс, значення, ...], нові точки сліду, положення
  function delta() {
    const d = [];
    for (const i of dirty) d.push(i, grid[i]);
    dirty.clear();
    const tr = trail.slice(trailSent);
    trailSent = trail.length;
    return { map: { d, tr, pose: poseOut(), us: usOut(), st: stats, mk: markersOut() } };
  }

  // команди зі сторінки: "!map reset"
  function command(cmd) {
    if (cmd === "!map reset") { reset(true); return true; }
    if (cmd === "!map clear") { reset(false); return true; }
    return false;
  }

  process.on("SIGINT", () => { if (changed) save(); process.exit(0); });
  process.on("SIGTERM", () => { if (changed) save(); process.exit(0); });

  return { onCarFast, full, delta, command, reset, save, markersSeen, usNow, turned: () => turned };
}

module.exports = { createMapper, CELL, SIZE };
