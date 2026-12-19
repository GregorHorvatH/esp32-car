// Мітки ArUco на стінах: камера бачить мітку -> де вона відносно машинки (відстань, напрям, поворот).
//
// Кадри беремо з того ж потоку, що й відео для глядачів (server.js), декодуємо JPEG і шукаємо
// мітки словника ARUCO_4X4 (як DICT_4X4_50 в OpenCV, номери 0..49). Мітку клеять на стіну рівно,
// стрілкою «верх» угору, низом трохи вище плінтуса — камера машинки низько.
//
// Геометрія без двозначностей: висота лівого і правого країв мітки в пікселях дає відстань до
// кожного краю (z = f·S/h), а їх положення в кадрі — зсув уліво-вправо. Звідси центр мітки
// і напрям її площини (нормаль) у системі машинки.
//
// Фокусна відстань f (пікселі) калібрується сама: коли машинка дивиться на мітку прямо, ультразвук
// міряє відстань до тієї ж стіни. Медіана замірів зберігається в camera-calib.json.

"use strict";
const fs = require("fs");
const path = require("path");
const jpeg = require("jpeg-js");
const { AR } = require("js-aruco2");
require("js-aruco2/src/dictionaries/aruco_4x4_1000");

const MARKER_MM = +(process.env.MARKER_MM || 160);   // сторона чорного квадрата на роздруківці
const MAX_ID = 50;
const MIN_EDGE_PX = 18;          // менші мітки — надто неточні (~3,5 м для 160 мм)
const F_DEFAULT = 270;           // поки не відкалібровано (заміряно 2026-12-08: ~270 при 480×320)
const EVERY_MS = 90;
const CAL_N = 20;                // калібрування: стільки узгоджених замірів поспіль             // ~11 кадрів/с досить

function createAruco({ dir, log = () => {}, onMarkers, usNow }) {
  const FILE = path.join(dir, "camera-calib.json");
  const det = new AR.Detector({ dictionaryName: "ARUCO_4X4_1000", maxHammingDistance: 0 });
  let f = F_DEFAULT, fSamples = [], calibrated = false;
  try { const c = JSON.parse(fs.readFileSync(FILE, "utf8")); if (c.f > 100) { f = c.f; calibrated = true; } } catch { /* ще немає */ }
  let lastAt = 0, frames = 0, seenIds = [], seenAt = 0;

  // Один кадр (JPEG) з відеопотоку
  function onFrame(buf) {
    const now = Date.now();
    if (now - lastAt < EVERY_MS) return;
    lastAt = now;
    let img;
    try { img = jpeg.decode(buf, { useTArray: true, formatAsRGBA: true }); } catch { return; }
    frames++;
    // бібліотека не читає код, якщо клітинка мітки менша ~7 пікселів; удвічі більший кадр
    // (білінійно) дає читати до ~3 пікселів на клітинку — це вдвічі далі. Але на збільшеному кадрі
    // губляться близькі великі мітки (вікно порогу мале для суцільного чорного), тож спершу — як є
    let raw = det.detect(img).filter(m => m.id < MAX_ID);
    if (!raw.length) raw = det.detect(upscale2(img)).map(m => ({ id: m.id, corners: m.corners.map(p => ({ x: (p.x - 0.5) / 2, y: (p.y - 0.5) / 2 })) }));
    const found = raw
      .filter((m, i, all) => m.id < MAX_ID && all.findIndex(o => o.id === m.id) === i)   // буває, що та сама двічі
      .map(m => measure(m, img.width, img.height)).filter(Boolean);
    if (found.length) { seenIds = found.map(o => o.id); seenAt = now; }
    if (found.length) { calibrate(found); onMarkers(found, now); }
  }

  // Кути (x управо, y вниз): 0 — верхній лівий, далі за год. стрілкою, у власній орієнтації мітки
  function measure(m, W, H) {
    const c = m.corners;
    const hL = Math.hypot(c[0].x - c[3].x, c[0].y - c[3].y), hR = Math.hypot(c[1].x - c[2].x, c[1].y - c[2].y);
    const wT = Math.hypot(c[0].x - c[1].x, c[0].y - c[1].y), wB = Math.hypot(c[3].x - c[2].x, c[3].y - c[2].y);
    if (Math.min(hL, hR) < MIN_EDGE_PX) return null;
    // мітка має стояти «верхом» угору: ліві кути лівіше правих, верхні вище нижніх
    if (c[1].x + c[2].x < c[0].x + c[3].x || c[3].y + c[2].y < c[0].y + c[1].y) return null;
    if (Math.max(wT, wB) > 1.15 * Math.max(hL, hR)) return null;   // ширша, ніж висока — щось не те
    const uL = (c[0].x + c[3].x) / 2 - W / 2, uR = (c[1].x + c[2].x) / 2 - W / 2;
    return { id: m.id, hL, hR, uL, uR, h: (hL + hR) / 2 };
  }

  // Положення мітки в системі машинки (камери), мм: fwd — вперед, left — уліво; phi — напрям нормалі
  // мітки (з мітки до камери) відносно курсу машинки; bearing — напрям на мітку
  function geometry(o) {
    const zL = f * MARKER_MM / o.hL, zR = f * MARKER_MM / o.hR;
    const xL = o.uL * zL / f, xR = o.uR * zR / f;                  // управо
    const xc = (xL + xR) / 2, zc = (zL + zR) / 2;
    const ex = xR - xL, ez = zR - zL;                              // уздовж мітки зліва направо
    return { id: o.id, h: o.h, fwd: zc, left: -xc, dist: Math.hypot(xc, zc), bearing: Math.atan2(-xc, zc),
      phi: Math.atan2(-ez, -ex) };     // нормаль (ez, −ex) у (право, вперед); мітка прямо перед нами — phi = π
  }

  function calibrate(found) {
    if (calibrated) return;
    const us = usNow();                                            // { mm, at }
    if (!us || !us.mm || Date.now() - us.at > 600 || us.mm < 250 || us.mm > 1800) return;
    for (const o of found) {
      const g = geometry(o);
      const facing = Math.abs(Math.atan2(Math.sin(g.phi - Math.PI), Math.cos(g.phi - Math.PI)));   // 0 — мітка прямо до нас
      if (Math.abs(g.bearing) > 0.07 || facing > 0.25 || o.h < 30) continue;
      fSamples.push(o.h * us.mm / MARKER_MM);
      if (fSamples.length > CAL_N) fSamples.shift();
      // ~2 с стоїмо перед міткою і заміри збігаються в межах 8% — значить, ультразвук бачить ту саму
      // стіну, а мітка рівна. Тоді записуємо раз і більше не чіпаємо (до «перекалібрувати»).
      if (fSamples.length === CAL_N) {
        const s = [...fSamples].sort((a, b) => a - b), med = s[CAL_N >> 1];
        if ((s[CAL_N - 1] - s[0]) / med > 0.08) continue;
        f = Math.round(med); calibrated = true; fSamples = [];
        fs.writeFile(FILE, JSON.stringify({ f, marker: MARKER_MM, at: new Date().toISOString() }), () => {});
        log(`aruco: focal ${f}px`);
        return;
      }
    }
  }

  function recalibrate() { calibrated = false; fSamples = []; log("aruco: recalibrate"); }
  const status = () => ({ f, calibrated, fN: fSamples.length, frames, seen: Date.now() - seenAt < 1000 ? seenIds : [], marker: MARKER_MM });
  return { onFrame, geometry, status, recalibrate };
}

// Сірий кадр удвічі більший (білінійно); детектору досить каналу R
function upscale2(img) {
  const w = img.width, h = img.height, W = w * 2, H = h * 2, s = img.data, d = new Uint8ClampedArray(W * H * 4);
  for (let y = 0; y < H; y++) {
    const fy = Math.max(0, (y - 0.5) / 2), y0 = Math.min(h - 1, fy | 0), y1 = Math.min(h - 1, y0 + 1), ty = fy - y0;
    for (let x = 0; x < W; x++) {
      const fx = Math.max(0, (x - 0.5) / 2), x0 = Math.min(w - 1, fx | 0), x1 = Math.min(w - 1, x0 + 1), tx = fx - x0;
      const g = i => (s[i * 4] * 77 + s[i * 4 + 1] * 150 + s[i * 4 + 2] * 29) >> 8;
      const v = (g(y0 * w + x0) * (1 - tx) + g(y0 * w + x1) * tx) * (1 - ty) + (g(y1 * w + x0) * (1 - tx) + g(y1 * w + x1) * tx) * ty;
      const o = (y * W + x) * 4;
      d[o] = d[o + 1] = d[o + 2] = v; d[o + 3] = 255;
    }
  }
  return { width: W, height: H, data: d };
}

// Сторінка для друку: одна мітка на аркуш A4, сторона чорного квадрата — MARKER_MM
// fix — поправка на принтер: якщо квадрат вийшов меншим, fix = потрібне / виміряне (напр. 160/153).
// test — перша сторінка лише з контуром квадрата: перевірити розмір, не витрачаючи тонер.
function markersPage({ ids = [...Array(10).keys()], fix = 1, test = true } = {}) {
  const dic = new AR.Dictionary("ARUCO_4X4_1000");
  const mm = (MARKER_MM * fix).toFixed(2);
  // SVG бібліотеки — 8×8 клітинок: біле поле, чорна рамка, 4×4 біти. Біле поле обрізаємо (папір і так білий),
  // щоб чорний квадрат був рівно MARKER_MM і вліз на A4
  const pages = (test ? [`<section><div class="top">▲ верх · тестова сторінка</div>
      <svg width="${mm}mm" height="${mm}mm" viewBox="0 0 160 160"><rect x="0.25" y="0.25" width="159.5" height="159.5" fill="none" stroke="black" stroke-width="0.5"/></svg>
      <div class="cap">контур має бути рівно <b>${MARKER_MM} × ${MARKER_MM} мм</b>. Якщо так — друкуйте решту з тими самими налаштуваннями</div></section>`] : [])
    .concat(ids.map(id => {
      const svg = dic.generateSVG(id).replace('viewBox="0 0 8 8"', 'viewBox="1 1 6 6"')
        .replace("<svg ", `<svg width="${mm}mm" height="${mm}mm" `);
      return `<section><div class="top">▲ верх</div>${svg}<div class="cap">мітка <b>${id}</b> · чорний квадрат ${MARKER_MM} мм — переміряйте після друку</div></section>`;
    })).join("");
  return `<!doctype html><html lang="uk"><head><meta charset="utf-8"><title>Мітки ArUco</title><style>
 @page { size: A4; margin: 10mm; }
 body { font: 14px system-ui, sans-serif; margin: 0; }
 .help { padding: 16px; max-width: 720px; } @media print { .help { display: none; } }
 section { page-break-after: always; display: grid; justify-items: center; gap: 4mm; padding-top: 10mm; }
 .top { font-size: 18px; } .cap { color: #444; }
 svg { shape-rendering: crispEdges; }
</style></head><body>
<div class="help"><h2>Мітки для карти</h2><ul>
<li>Друкуйте в масштабі <b>100%</b> («Фактичний розмір», без «Підігнати під сторінку»), на матовому папері.</li>
<li>Після друку переміряйте чорний квадрат: має бути ${MARKER_MM} мм. Якщо ні — скажіть, яким вийшов.</li>
<li>Клейте рівно, стрілкою вгору, низом трохи вище плінтуса, на різних стінах. Кожен номер — лише один раз.</li>
<li>Ця сторінка — для друку (Ctrl/⌘+P).</li></ul></div>
${pages}</body></html>`;
}

module.exports = { createAruco, markersPage, MARKER_MM };
