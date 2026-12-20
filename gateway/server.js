#!/usr/bin/env node
// Посередник між інтернетом і машинкою (камерою ESP32).
//
//   телефон ──HTTPS (Tailscale Funnel)──► цей сервер ──Wi‑Fi──► камера (сторінка, WebSocket, відео)
//
// Що робить:
//   * вхід за логіном і паролем (паролі — лише хеші scrypt у users.json), сесія в cookie
//   * захист від підбору: після 5 невдалих спроб — блокування на 15 хв (на логін і на адресу)
//   * одне відео з камери роздається всім глядачам (камера бачить лише одного клієнта)
//   * одне з'єднання WebSocket з камерою: метрики — всім, команди — лише від того, хто керує
//   * керує одна людина; інший глядач може попросити керування, водій віддає або відмовляє
//   * прошивка машинки й інші службові адреси звідси недоступні (лише вдома, напряму)
//
// Користувачі:
//   node server.js adduser <ім'я>   — створити; пароль питає (приховано, двічі), Enter — згенерувати
//   node server.js passwd <ім'я>    — новий пароль (так само)
//   node server.js deluser <ім'я>
//   node server.js users
//
// Налаштування — змінні середовища (див. README.md): CAMERA, PORT, BIND, COOKIE_SECURE.

"use strict";
const http = require("http");
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");
const zlib = require("zlib");
const { WebSocketServer, WebSocket } = require("ws");

const CAMERA = process.env.CAMERA || "192.168.0.230";
const PORT = +(process.env.PORT || 8080);
const BIND = process.env.BIND || "127.0.0.1";          // Funnel приходить на localhost
const COOKIE_SECURE = process.env.COOKIE_SECURE !== "0";  // через Funnel завжди HTTPS
const DATA = process.env.DATA_DIR || __dirname;
const USERS_FILE = path.join(DATA, "users.json");
const SESSIONS_FILE = path.join(DATA, "sessions.json");
const LOG_FILE = path.join(DATA, "access.log");

const SESSION_DAYS = 30;
const FAIL_LIMIT = 5, FAIL_WINDOW_MS = 15 * 60e3, LOCK_MS = 15 * 60e3;
const CMD_ALLOWED = new Set("DSCMXBGLRVHPQT");          // команди сторінки (див. esp32_camera/web.cpp)

// ======================= журнал =======================
function log(...a) {
  const line = `${new Date().toISOString()} ${a.join(" ")}`;
  console.log(line);
  fs.appendFile(LOG_FILE, line + "\n", () => {});
}

// ======================= користувачі =======================
const loadJson = (f, def) => { try { return JSON.parse(fs.readFileSync(f, "utf8")); } catch { return def; } };
const saveJson = (f, v) => { fs.writeFileSync(f + ".tmp", JSON.stringify(v, null, 1), { mode: 0o600 }); fs.renameSync(f + ".tmp", f); };

function hashPassword(pw, salt = crypto.randomBytes(16).toString("hex")) {
  const hash = crypto.scryptSync(pw, salt, 32, { N: 16384, r: 8, p: 1 }).toString("hex");
  return { salt, hash };
}
function genPassword() {                       // 4 групи по 4 символи без схожих літер: k7pd-3rxm-...
  const abc = "abcdefghjkmnpqrstuvwxyz23456789";
  const b = crypto.randomBytes(16);
  let s = "";
  for (let i = 0; i < 16; i++) s += (i && i % 4 === 0 ? "-" : "") + abc[b[i] % abc.length];
  return s;
}

const PW_MIN = 8;

// Прочитати пароль з термінала, не показуючи його (зірочки замість символів)
let pipeBuf = "";                              // залишок уведення, коли пароль подають через pipe
function askHidden(prompt) {
  return new Promise((resolve, reject) => {
    const inp = process.stdin;
    process.stdout.write(prompt);
    if (!inp.isTTY) {                            // не термінал (напр. передали через pipe) — по рядку
      const take = () => {
        const i = pipeBuf.indexOf("\n");
        if (i < 0) return false;
        const line = pipeBuf.slice(0, i).replace(/\r$/, "");
        pipeBuf = pipeBuf.slice(i + 1);
        process.stdout.write("\n");
        resolve(line);
        return true;
      };
      if (take()) return;
      inp.setEncoding("utf8");
      const onData = d => { pipeBuf += d; if (take()) { inp.off("data", onData); inp.pause(); } };
      const onEnd = () => { inp.off("data", onData); pipeBuf += "\n"; take(); };
      inp.on("data", onData);
      inp.once("end", onEnd);
      inp.resume();
      return;
    }
    let pw = "";
    inp.setRawMode(true);
    inp.setEncoding("utf8");
    const onData = d => {
      for (const ch of d) {
        if (ch === "\r" || ch === "\n") {
          inp.setRawMode(false); inp.off("data", onData); inp.pause();
          process.stdout.write("\n");
          return resolve(pw);
        }
        if (ch === "\u0003") { inp.setRawMode(false); process.stdout.write("\n"); return reject(new Error("скасовано")); }   // Ctrl+C
        if (ch === "\u007f" || ch === "\b") { if (pw) { pw = [...pw].slice(0, -1).join(""); process.stdout.write("\b \b"); } continue; }
        if (ch < " ") continue;
        pw += ch;
        process.stdout.write("*");
      }
    };
    inp.on("data", onData);
    inp.resume();
  });
}

// Пароль для adduser/passwd: свій (двічі) або порожній — згенерувати
async function choosePassword() {
  for (;;) {
    const a = await askHidden(`Пароль (мінімум ${PW_MIN} символів; Enter — згенерувати): `);
    if (!a) return { pw: genPassword(), generated: true };
    if ([...a].length < PW_MIN) { console.error(`Закороткий: потрібно хоча б ${PW_MIN} символів`); continue; }
    if (a.trim() !== a) { console.error("Пароль не може починатися чи закінчуватися пробілом"); continue; }
    const b = await askHidden("Ще раз: ");
    if (a !== b) { console.error("Паролі не збігаються, спробуйте ще раз"); continue; }
    return { pw: a, generated: false };
  }
}

async function cli(args) {
  const [cmd, name] = args;
  const users = loadJson(USERS_FILE, {});
  const need = () => { if (!name || !/^[\p{L}\p{N}_.-]{1,32}$/u.test(name)) { console.error("Ім'я: 1–32 літери/цифри"); process.exit(1); } };
  if (cmd === "adduser" || cmd === "passwd") {
    need();
    if (cmd === "adduser" && users[name]) { console.error(`${name} вже є (новий пароль: passwd ${name})`); process.exit(1); }
    if (cmd === "passwd" && !users[name]) { console.error(`${name} немає`); process.exit(1); }
    let pw, generated;
    try { ({ pw, generated } = await choosePassword()); }
    catch { console.error("Скасовано, нічого не змінено"); process.exit(1); }
    users[name] = hashPassword(pw);
    saveJson(USERS_FILE, users);
    // сесії цього користувача більше не дійсні
    const ses = loadJson(SESSIONS_FILE, {});
    for (const [t, s] of Object.entries(ses)) if (s.u === name) delete ses[t];
    saveJson(SESSIONS_FILE, ses);
    if (generated) console.log(`Логін: ${name}\nПароль: ${pw}\n(пароль ніде не зберігається — передайте його зараз)`);
    else console.log(`Готово: ${name}, пароль збережено (лише як хеш)${cmd === "passwd" ? "; старі входи скинуто" : ""}`);
  } else if (cmd === "deluser") {
    need();
    delete users[name];
    saveJson(USERS_FILE, users);
    const ses = loadJson(SESSIONS_FILE, {});
    for (const [t, s] of Object.entries(ses)) if (s.u === name) delete ses[t];
    saveJson(SESSIONS_FILE, ses);
    console.log(`${name} видалено`);
  } else if (cmd === "users") {
    console.log(Object.keys(users).join("\n") || "(нікого)");
  } else {
    console.log("adduser <ім'я> | passwd <ім'я> | deluser <ім'я> | users");
  }
  process.exit(0);
}
if (process.argv[2]) { cli(process.argv.slice(2)); return; }

let users = loadJson(USERS_FILE, {});
fs.watchFile(USERS_FILE, { interval: 2000 }, () => { users = loadJson(USERS_FILE, {}); });

function checkPassword(name, pw) {
  const u = Object.prototype.hasOwnProperty.call(users, name) ? users[name] : null;
  const salt = u ? u.salt : "0".repeat(32);    // однаковий час і для неіснуючого імені
  const { hash } = hashPassword(String(pw).slice(0, 200), salt);
  const ok = crypto.timingSafeEqual(Buffer.from(hash, "hex"), Buffer.from(u ? u.hash : "0".repeat(64), "hex"));
  return !!u && ok;
}

// ======================= сесії =======================
let sessions = loadJson(SESSIONS_FILE, {});
const saveSessions = () => saveJson(SESSIONS_FILE, sessions);
function newSession(u) {
  const t = crypto.randomBytes(32).toString("base64url");
  sessions[t] = { u, exp: Date.now() + SESSION_DAYS * 864e5 };
  saveSessions();
  return t;
}
function cookies(req) {
  const out = {};
  for (const part of (req.headers.cookie || "").split(";")) {
    const i = part.indexOf("=");
    if (i > 0) out[part.slice(0, i).trim()] = part.slice(i + 1).trim();
  }
  return out;
}
function sessionUser(req) {
  const t = cookies(req).sid;
  const s = t && Object.prototype.hasOwnProperty.call(sessions, t) ? sessions[t] : null;
  if (!s) return null;
  if (s.exp < Date.now() || !users[s.u]) { delete sessions[t]; saveSessions(); return null; }
  return s.u;
}
setInterval(() => {
  let changed = false;
  for (const [t, s] of Object.entries(sessions)) if (s.exp < Date.now()) { delete sessions[t]; changed = true; }
  if (changed) saveSessions();
}, 3600e3).unref();

// ======================= захист від підбору =======================
const fails = new Map();   // ключ -> { n, first, lockUntil }
function clientIp(req) {
  // Tailscale Funnel/Serve передає справжню адресу в X-Forwarded-For; без проксі — адреса з'єднання
  const xf = req.headers["x-forwarded-for"];
  return (xf ? String(xf).split(",")[0] : req.socket.remoteAddress || "").trim();
}
function locked(keys) {
  const now = Date.now();
  return keys.some(k => (fails.get(k)?.lockUntil || 0) > now);
}
function noteFail(keys) {
  const now = Date.now();
  for (const k of keys) {
    let f = fails.get(k);
    if (!f || now - f.first > FAIL_WINDOW_MS) f = { n: 0, first: now, lockUntil: 0 };
    if (++f.n >= FAIL_LIMIT) f.lockUntil = now + LOCK_MS;
    fails.set(k, f);
  }
}

// ======================= HTTP =======================
const SEC_HEADERS = {
  "X-Frame-Options": "DENY",
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "no-referrer",
  "Cache-Control": "no-store",
};
function send(res, code, type, body, extra = {}) {
  res.writeHead(code, { ...SEC_HEADERS, "Content-Type": type, ...extra });
  res.end(body);
}
const esc = s => String(s).replace(/[&<>"']/g, c => `&#${c.charCodeAt(0)};`);

function loginPage(msg = "") {
  return `<!doctype html><html lang="uk"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>ESP32 Car — вхід</title>
<style>
 body{margin:0;min-height:100vh;display:grid;place-items:center;background:#0f1115;color:#e6e8ee;font:15px system-ui,sans-serif}
 form{background:#181b22;border:1px solid #2a2f3a;border-radius:12px;padding:24px;width:min(320px,86vw);display:grid;gap:12px}
 h1{font-size:18px;margin:0 0 4px} label{display:grid;gap:4px;color:#8b93a5;font-size:13px}
 input{font:inherit;color:#e6e8ee;background:#232835;border:1px solid #2a2f3a;border-radius:8px;padding:10px}
 button{font:inherit;color:#fff;background:#4f8cff;border:0;border-radius:8px;padding:11px;cursor:pointer}
 .err{color:#ff6b6b;font-size:13px;min-height:1em}
</style></head><body>
<form method="post" action="/login">
 <h1>🚗 ESP32 Car</h1>
 <label>Логін<input name="u" autocomplete="username" autocapitalize="none" required autofocus></label>
 <label>Пароль<input name="p" type="password" autocomplete="current-password" required></label>
 <div class="err">${esc(msg)}</div>
 <button>Увійти</button>
</form></body></html>`;
}

function readBody(req, limit = 4096) {
  return new Promise((resolve, reject) => {
    let size = 0; const chunks = [];
    req.on("data", c => { size += c.length; if (size > limit) { reject(new Error("too big")); req.destroy(); } else chunks.push(c); });
    req.on("end", () => resolve(Buffer.concat(chunks).toString("utf8")));
    req.on("error", reject);
  });
}

async function handleLogin(req, res) {
  let form;
  try { form = new URLSearchParams(await readBody(req)); } catch { return send(res, 413, "text/plain", "too big"); }
  const u = (form.get("u") || "").trim(), p = form.get("p") || "";
  const ip = clientIp(req);
  const keys = ["ip:" + ip, "u:" + u.toLowerCase()];
  if (locked(keys)) {
    log("login-locked", JSON.stringify(u), ip);
    return send(res, 429, "text/html; charset=utf-8", loginPage("Забагато спроб. Спробуйте за 15 хвилин."));
  }
  if (!checkPassword(u, p)) {
    noteFail(keys);
    log("login-fail", JSON.stringify(u), ip);
    await new Promise(r => setTimeout(r, 600));          // гальмуємо підбір
    return send(res, 401, "text/html; charset=utf-8", loginPage("Неправильний логін або пароль"));
  }
  for (const k of keys) fails.delete(k);
  const t = newSession(u);
  log("login", u, ip);
  res.writeHead(303, {
    ...SEC_HEADERS, Location: "/",
    "Set-Cookie": `sid=${t}; Path=/; HttpOnly; SameSite=Lax; Max-Age=${SESSION_DAYS * 86400}${COOKIE_SECURE ? "; Secure" : ""}`,
  });
  res.end();
}

// Сторінка камери з позначкою «через посередника» (сторінка тоді бере відео з /stream і показує, хто керує)
let pageCache = { at: 0, html: null };
function cameraGet(p, port = 80, timeout = 5000) {
  return new Promise((resolve, reject) => {
    const r = http.get({ host: CAMERA, port, path: p, timeout }, res => {
      const chunks = [];
      res.on("data", c => chunks.push(c));
      res.on("end", () => resolve({ status: res.statusCode, headers: res.headers, body: Buffer.concat(chunks) }));
    });
    r.on("timeout", () => r.destroy(new Error("timeout")));
    r.on("error", reject);
  });
}
async function cameraPage() {
  if (pageCache.html && Date.now() - pageCache.at < 30e3) return pageCache.html;
  const r = await cameraGet("/");
  let html = (r.headers["content-encoding"] === "gzip" ? zlib.gunzipSync(r.body) : r.body).toString("utf8");
  html = html.replace("<head>", "<head><script>window.GW=true</script>");
  pageCache = { at: Date.now(), html };
  return html;
}

const server = http.createServer(async (req, res) => {
  const url = new URL(req.url, "http://x");
  const p = url.pathname;
  try {
    if (p === "/login" && req.method === "GET") return send(res, 200, "text/html; charset=utf-8", loginPage());
    if (p === "/login" && req.method === "POST") return await handleLogin(req, res);
    if (p === "/logout") {
      const t = cookies(req).sid;
      if (t && sessions[t]) { delete sessions[t]; saveSessions(); }
      res.writeHead(303, { ...SEC_HEADERS, Location: "/login", "Set-Cookie": "sid=; Path=/; Max-Age=0" });
      return res.end();
    }

    const user = sessionUser(req);
    if (!user) {
      if (req.method === "GET" && (p === "/" || p === "/index.html")) { res.writeHead(303, { ...SEC_HEADERS, Location: "/login" }); return res.end(); }
      return send(res, 401, "text/plain", "login required");
    }
    if (req.method !== "GET") return send(res, 405, "text/plain", "not allowed");

    if (p === "/" || p === "/index.html") {
      const html = await cameraPage();
      const gz = /\bgzip\b/.test(req.headers["accept-encoding"] || "");
      return send(res, 200, "text/html; charset=utf-8", gz ? zlib.gzipSync(html) : html, gz ? { "Content-Encoding": "gzip" } : {});
    }
    if (p === "/stream") return video.add(req, res, user, url.searchParams.get("take") === "1");
    if (p === "/melodies.json") {               // ноти мелодій машинки — для звуку в браузері
      const r = await cameraGet(p);
      const extra = r.headers["content-encoding"] ? { "Content-Encoding": r.headers["content-encoding"] } : {};
      return send(res, r.status, "application/json", r.body, { ...extra, "Cache-Control": "max-age=3600" });
    }
    if (p === "/photo") {                       // фото у великій роздільності (камера, порт 81)
      const fs = +url.searchParams.get("fs") || 14, q = +url.searchParams.get("q") || 0;
      const r = await cameraGet(`/photo?fs=${fs}` + (q ? `&q=${q}` : ""), 81, 30000);
      const extra = r.headers["x-photo"] ? { "X-Photo": r.headers["x-photo"], "Cache-Control": "no-store" } : {};
      return send(res, r.status, r.headers["content-type"] || "application/octet-stream", r.body, extra);
    }
    if (p === "/capture" || p === "/car/tracks" || p === "/car/status") {
      const r = await cameraGet(p, p === "/capture" ? 81 : 80);
      return send(res, r.status, r.headers["content-type"] || "application/octet-stream", r.body);
    }
    return send(res, 404, "text/plain", "not found");
  } catch (e) {
    log("error", p, e.message);
    if (!res.headersSent) send(res, 502, "text/plain", "camera unavailable");
    else res.destroy();
  }
});

// ======================= відео: один потік з камери — усім =======================
// Відео: з камери тягнемо ОДИН потік і роздаємо його всім, хто дивиться через gateway.
// Камера віддає відео лише одному глядачу. Якщо його вже дивиться хтось у локальній мережі,
// камера відповідає 409 — тоді й ми відповідаємо 409, а сторінка показує «дивиться інший глядач»
// і кнопку, що забирає відео (/stream?take=1 → камері ?take=1).
const video = (() => {
  const BOUNDARY = "frame";
  const clients = new Set();        // відповіді, які вже отримують кадри
  const waiting = new Set();        // чекають, поки камера відповість (200 або 409)
  let upstream = null, live = false, idleTimer = null, retryTimer = null, buf = Buffer.alloc(0);
  let busyAt = 0;                   // коли камера востаннє сказала «зайнято»
  const BUSY_MS = 3000;
  const head200 = { ...SEC_HEADERS, "Content-Type": `multipart/x-mixed-replace;boundary=${BOUNDARY}` };

  function connect(take = false) {
    if (upstream || !(clients.size + waiting.size)) return;
    buf = Buffer.alloc(0); live = false;
    const req = http.get({ host: CAMERA, port: 81, path: "/stream" + (take ? "?take=1" : ""), timeout: 8000 }, res => {
      if (res.statusCode === 409) { res.resume(); return busy(); }
      if (res.statusCode !== 200) { res.resume(); return retry(); }
      live = true; busyAt = 0;
      for (const w of waiting) { w.writeHead(200, head200); clients.add(w); }
      waiting.clear();
      res.on("data", onData);
      res.on("end", retry);
      res.on("error", retry);
    });
    req.on("timeout", () => req.destroy(new Error("timeout")));   // тиша 8 с — перепідключитись
    req.on("error", retry);
    upstream = req;
  }
  function drop() { if (upstream) { upstream.destroy(); upstream = null; } live = false; }
  function retry() {
    drop();
    clearTimeout(retryTimer);
    if (clients.size + waiting.size) retryTimer = setTimeout(connect, 1500);
  }
  // Камера зайнята іншим глядачем: усім нашим — 409 (сторінки самі перепитають за кілька секунд)
  function busy() {
    drop(); busyAt = Date.now();
    for (const w of waiting) send(w, 409, "text/plain", "busy");
    waiting.clear();
    for (const c of clients) c.end();
    clients.clear();
  }
  // Розбір: "\r\n--frame\r\nContent-Type: image/jpeg\r\nContent-Length: N\r\n\r\n<N байтів JPEG>"
  function onData(chunk) {
    buf = buf.length ? Buffer.concat([buf, chunk]) : chunk;
    for (;;) {
      const sep = buf.indexOf("--" + BOUNDARY + "\r\n");
      if (sep < 0) { if (buf.length > 1 << 20) buf = Buffer.alloc(0); return; }
      const hdrEnd = buf.indexOf("\r\n\r\n", sep);
      if (hdrEnd < 0) return;
      const m = /Content-Length:\s*(\d+)/i.exec(buf.subarray(sep, hdrEnd).toString("latin1"));
      if (!m) { buf = buf.subarray(hdrEnd + 4); continue; }
      const len = +m[1], start = hdrEnd + 4;
      if (buf.length < start + len) return;
      broadcast(buf.subarray(start, start + len));
      buf = buf.subarray(start + len);
    }
  }
  function broadcast(jpeg) {
    const head = Buffer.from(`--${BOUNDARY}\r\nContent-Type: image/jpeg\r\nContent-Length: ${jpeg.length}\r\n\r\n`);
    for (const res of clients) {
      if (res.writableLength > 256 * 1024) continue;            // повільний глядач — пропускає кадри
      res.write(head); res.write(Buffer.from(jpeg)); res.write("\r\n");
    }
  }
  function add(req, res, user, take) {
    if (!take && !live && Date.now() - busyAt < BUSY_MS) return send(res, 409, "text/plain", "busy");
    clearTimeout(idleTimer);
    req.on("close", () => {
      clients.delete(res); waiting.delete(res);
      if (!(clients.size + waiting.size)) idleTimer = setTimeout(() => { if (!(clients.size + waiting.size)) retry(); }, 5000);
    });
    if (live) { res.writeHead(200, head200); clients.add(res); return; }
    waiting.add(res);
    if (take && upstream) drop();                                 // ще чекаємо відповіді без take — перепитаємо з take
    clearTimeout(retryTimer);
    connect(take);
  }
  return { add, count: () => clients.size };
})();

// ======================= WebSocket: метрики всім, команди — від того, хто керує =======================
const wss = new WebSocketServer({ noServer: true, maxPayload: 1024 });
const peers = new Set();          // { ws, user, id }
let driver = null;                // peer, який зараз керує
let camWs = null, camRetry = null;

function camConnect() {
  if (camWs) return;
  const ws = new WebSocket(`ws://${CAMERA}/ws`);
  camWs = ws;
  ws.on("message", (data, isBinary) => {
    if (isBinary) return;
    const text = data.toString();
    for (const p of peers) if (p.ws.readyState === 1 && p.ws.bufferedAmount < 128 * 1024) p.ws.send(text);
  });
  const gone = () => {
    if (camWs !== ws) return;
    camWs = null;
    clearTimeout(camRetry);
    camRetry = setTimeout(() => { if (peers.size) camConnect(); }, 1500);
  };
  ws.on("close", gone);
  ws.on("error", gone);
}
function camSend(cmd) { if (camWs && camWs.readyState === WebSocket.OPEN) camWs.send(cmd); }

// Запити керування: глядач просить, водій віддає або відмовляє.
// Якщо водій нічого не робить ASK_IDLE_MS — керування переходить саме; без відповіді запит згасає за ASK_TTL_MS.
const ASK_IDLE_MS = 20e3, ASK_TTL_MS = 60e3;
let peerSeq = 0;
const asks = () => [...peers].filter(p => p.askAt).sort((a, b) => a.askAt - b.askAt);

function gwState() {
  const names = [...new Set([...peers].map(p => p.user))];
  const reqs = asks().map(p => ({ id: p.id, user: p.user }));
  for (const p of peers) {
    const g = { user: p.user, driver: driver ? driver.user : null, you: driver === p, online: names,
                asked: !!p.askAt, requests: driver === p ? reqs : [], streams: video.count() };
    if (p.note) { g.note = p.note; p.note = null; }
    if (p.ws.readyState === 1) p.ws.send(JSON.stringify({ gw: g }));
  }
}
function setDriver(p) {
  if (driver === p) return;
  if (driver) camSend("D 0 0 0");               // попередній водій більше не керує — зупинити
  driver = p;
  if (p) { p.askAt = 0; p.lastCmd = Date.now(); }
  log("driver", p ? p.user : "-");
  gwState();
}
function ask(p) {
  if (!driver) return setDriver(p);              // ніхто не керує — просто беремо
  if (driver === p || p.askAt) return;
  p.askAt = Date.now();
  log("ask", p.user, "->", driver.user);
  gwState();
}
function answer(from, id, give) {
  if (driver !== from) return;
  const p = [...peers].find(q => q.id === id && q.askAt);
  if (!p) return;
  if (give) { log("give", from.user, "->", p.user); return setDriver(p); }
  p.askAt = 0; p.note = `${from.user} не віддав(ла) керування`;
  log("deny", from.user, "->", p.user);
  gwState();
}
setInterval(() => {
  const now = Date.now(), list = asks();
  if (!list.length) return;
  if (driver && now - driver.lastCmd > ASK_IDLE_MS && now - list[0].askAt > 3e3) {
    log("give-idle", driver.user, "->", list[0].user);
    list[0].note = `${driver.user} не керував(ла) — керування ваше`;
    return setDriver(list[0]);
  }
  let changed = false;
  for (const p of list) if (now - p.askAt > ASK_TTL_MS) { p.askAt = 0; p.note = "немає відповіді"; changed = true; }
  if (changed) gwState();
}, 1000).unref();
setInterval(gwState, 5000).unref();

server.on("upgrade", (req, socket, head) => {
  const user = new URL(req.url, "http://x").pathname === "/ws" ? sessionUser(req) : null;
  // захист від чужих сайтів: WebSocket лише зі своєї сторінки
  const origin = req.headers.origin, host = req.headers["x-forwarded-host"] || req.headers.host;
  const okOrigin = !origin || (() => { try { return new URL(origin).host === host; } catch { return false; } })();
  if (!user || !okOrigin) { socket.write("HTTP/1.1 401 Unauthorized\r\n\r\n"); return socket.destroy(); }
  wss.handleUpgrade(req, socket, head, ws => {
    const peer = { ws, user, id: ++peerSeq, askAt: 0, lastCmd: 0, note: null };
    peers.add(peer);
    log("ws-open", user, clientIp(req));
    camConnect();
    gwState();
    ws.on("message", (data, isBinary) => {
      if (isBinary) return;
      const cmd = data.toString().slice(0, 100);
      if (cmd === "!take" || cmd === "!ask") return ask(peer);
      if (cmd === "!cancel") { if (peer.askAt) { peer.askAt = 0; gwState(); } return; }
      if (cmd.startsWith("!give ")) return answer(peer, +cmd.slice(6), true);
      if (cmd.startsWith("!deny ")) return answer(peer, +cmd.slice(6), false);
      if (cmd === "!release") { if (driver === peer) setDriver(null); return; }
      if (cmd === "Y") return camSend("Y");      // «покажіть таблиці задач» — від будь-якого глядача, не керування
      if (!CMD_ALLOWED.has(cmd[0])) return;
      if (!driver) setDriver(peer);             // ніхто не керує — керує той, хто почав
      if (driver !== peer) return;              // глядач — команди ігноруються
      peer.lastCmd = Date.now();
      camSend(cmd);
    });
    ws.on("close", () => {
      peers.delete(peer);
      if (driver === peer) {                    // водій пішов — керування першому, хто просив
        const next = asks()[0];
        setDriver(next || null);
      }
      log("ws-close", user);
      gwState();
    });
  });
});

server.listen(PORT, BIND, () => {
  log(`gateway: http://${BIND}:${PORT} -> camera ${CAMERA}; users: ${Object.keys(users).length}`);
  if (!Object.keys(users).length) log("УВАГА: немає жодного користувача — node server.js adduser <ім'я>");
});
