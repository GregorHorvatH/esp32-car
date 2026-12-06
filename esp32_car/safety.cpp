#include "safety.h"
#include "config.h"
#include "telemetry.h"

static volatile bool s_wallOn = SAFETY_WALL_DEFAULT, s_brakeOn = SAFETY_BRAKE_DEFAULT;
static volatile bool s_lineSticky = false;     // бачили стрічку від останнього safetyFilter (не пропустити вузьку)
static volatile uint8_t s_onLine = 0;          // біти темних каналів (шов теж): L=1, M=2, R=4
static volatile bool s_tape = false;           // підтверджено: це стрічка, а не шов
static volatile uint32_t s_lineSeenMs = 0;     // коли востаннє під машинкою було ≥ LINE_MIN_CH темних каналів
static volatile uint16_t s_speedMmS = 0;       // приблизна швидкість з команди моторам

// Стан стіни — змінює лише задача моторів
static int8_t s_block = 0;                     // від'їзд: 1 — заїхали вперед, -1 — задом, 2 — розворот/боком; 0 — ні
static Drive s_lastOut = DRIVE_STOP;           // що востаннє подали на колеса (реальний рух)
static Drive s_hit = DRIVE_STOP;               // рух, яким заїхали на стрічку
static Drive s_retreat = DRIVE_STOP;           // рух від'їзду (протилежний s_hit)
static uint32_t s_margin = 0;                  // скільки ще їхати, коли стрічка позаду
static bool s_seenOnWayBack = false;           // під час від'їзду стрічка була під датчиками
static uint32_t s_retreatAt = 0;               // коли почали автоматичний від'їзд
static bool s_hold = false;                    // після від'їзду рух «як s_hit» вимкнено, доки його не відпустять
static volatile int8_t s_blockPub = 0;
static volatile uint8_t s_brakePub = 0;

// ---------- Журнал подій (для налагодження, йде в швидкі метрики) ----------
// Пише лише задача моторів (safetyFilter), читає remote.cpp — дрібні поля, без м'ютекса.
struct SafetyEv { uint32_t ms; char t; int8_t a; int16_t want; uint16_t l[3]; uint16_t um; };
static constexpr int EV_N = 16;
static SafetyEv s_ev[EV_N];
static volatile uint32_t s_evCount = 0;
static volatile uint32_t s_darkUmPub = 0;

static void logEv(char t, int a, int want) {
  if (!SAFETY_LOG) return;
  SafetyEv &e = s_ev[s_evCount % EV_N];
  e.ms = millis(); e.t = t; e.a = a; e.want = want;
  for (int i = 0; i < 3; i++) e.l[i] = telemetry.line[i];
  e.um = min<uint32_t>(s_darkUmPub / 100, 65535);   // шлях над темним, 0.1 мм
  s_evCount = s_evCount + 1;
}

// t: O — темні канали (a = біти), T — стрічка підтверджена/ні (a), L — блок (a = напрям),
//    C — блок знято, W — бажаний напрям змінився (a), B — гальмо почало/закінчило (a = 0/1)
void safetyLogJson(char *buf, size_t cap, uint32_t now) {
  size_t len = 0;
  uint32_t n = s_evCount, from = n > EV_N ? n - EV_N : 0;
  len += snprintf(buf + len, cap - len, "[");
  for (uint32_t i = from; i < n && len < cap; i++) {
    const SafetyEv &e = s_ev[i % EV_N];
    len += snprintf(buf + len, cap - len, "%s[%lu,\"%c\",%d,%d,%u,%u,%u,%u]", i > from ? "," : "",
                    (unsigned long)(now - e.ms), e.t, e.a, e.want, e.l[0], e.l[1], e.l[2], e.um);
  }
  if (len < cap) snprintf(buf + len, cap - len, "]");
  else buf[0] = 0;
}

static inline bool dark(uint16_t v) { return LINE_DARK_HIGH ? v > LINE_THRESHOLD : v < LINE_THRESHOLD; }

void safetyLineSample(const uint16_t line[3]) {
  // Канал стає темним після LINE_DEBOUNCE темних замірів поспіль і світлим — після стількох же
  // світлих: мерехтіння на краю стрічки не скидає стан.
  static uint8_t run[3] = {0, 0, 0};
  static uint8_t on = 0;
  for (int i = 0; i < 3; i++) {
    bool d = dark(line[i]), cur = on >> i & 1;
    run[i] = d != cur ? run[i] + 1 : 0;
    if (run[i] >= LINE_DEBOUNCE) { on ^= 1 << i; run[i] = 0; }
  }
  s_onLine = on;

  // Стрічка, а не шов ламінату: темні щонайменше LINE_MIN_CH каналів одночасно
  // (довгий шов уздовж дошки — лише під одним) і так протягом LINE_MIN_MM шляху
  // (поперечний шов ~1 мм проскакуємо за кілька мм). Шлях — з команди моторам.
  static uint32_t darkUm = 0;
  int n = __builtin_popcount(on);
  if (n >= LINE_MIN_CH) {
    if (darkUm < LINE_MIN_MM * 1000) darkUm += s_speedMmS * SENSOR_PERIOD_MS;   // мм/с × мс = мкм
  } else {
    darkUm = 0;
  }
  s_darkUmPub = darkUm;
  s_tape = n >= LINE_MIN_CH && darkUm >= LINE_MIN_MM * 1000;
  if (s_tape) s_lineSticky = true;
  if (n >= LINE_MIN_CH) s_lineSeenMs = millis();   // для зняття блоку: ще (частково) на стрічці
}

// Складова «вперед-назад» команди: вперед + + + +, боком і розворот у сумі дають 0
static inline int fwdOf(const Drive &d) { return (d.m[0] + d.m[1] + d.m[2] + d.m[3]) / 4; }

static Drive scaleFwd(const Drive &d, int keepPct) {
  int f = fwdOf(d), cut = f - f * keepPct / 100;
  Drive o;
  for (int i = 0; i < 4; i++) o.m[i] = constrain(d.m[i] - cut, -255, 255);
  return o;
}

static inline int peakOf(const Drive &d) {
  int p = 0;
  for (int i = 0; i < 4; i++) p = max(p, abs((int)d.m[i]));
  return p;
}
static inline int32_t dot(const Drive &a, const Drive &b) {
  int32_t s = 0;
  for (int i = 0; i < 4; i++) s += (int32_t)a.m[i] * b.m[i];
  return s;
}
// Прибрати з d складову вздовж h (якщо d хоч трохи «туди ж», що h)
static Drive removeAlong(const Drive &d, const Drive &h) {
  int32_t dh = dot(d, h), hh = dot(h, h);
  if (dh <= 0 || hh == 0) return d;
  Drive o;
  for (int i = 0; i < 4; i++) o.m[i] = constrain((int32_t)d.m[i] - (int32_t)h.m[i] * dh / hh, -255, 255);
  return o;
}

// Наїхали на стрічку будь-яким рухом (вперед, задом, розворот, боком) -> машинка сама
// повторює цей рух у зворотний бік, доки стрічка не лишиться позаду (стояла на ній або
// проскочила по інерції і перетнула вдруге), плюс запас. Керування на цей час ігнорується.
// Датчик лінії спереду, тож після заїзду задом за стрічкою вже майже весь корпус —
// тоді запас більший (RETREAT_BACK_MARGIN_MS ≈ проїхати довжину машинки).
static void wallUpdate(bool sawLine, int wantDir) {
  if (!s_wallOn) { s_block = 0; s_hold = false; return; }
  uint32_t now = millis();
  bool onTape = __builtin_popcount(s_onLine) >= LINE_MIN_CH;
  if (s_block == 0) {
    if (sawLine && peakOf(s_lastOut) >= MOVE_MIN_PWR) {
      s_hit = s_lastOut;
      int f = fwdOf(s_hit), p = peakOf(s_hit);
      bool straight = abs(f) * 2 >= p;               // переважно вперед/назад
      s_block = !straight ? 2 : f > 0 ? 1 : -1;
      s_margin = s_block == -1 ? RETREAT_BACK_MARGIN_MS : RETREAT_MARGIN_MS;
      for (int i = 0; i < 4; i++) s_retreat.m[i] = -(int32_t)s_hit.m[i] * RETREAT_PWR / p;
      s_seenOnWayBack = onTape;
      s_retreatAt = now;
      logEv('L', s_block, wantDir);
    }
    return;
  }
  if (onTape) s_seenOnWayBack = true;
  bool behind = s_seenOnWayBack && !onTape && now - s_lineSeenMs > s_margin;
  bool timeout = now - s_retreatAt > RETREAT_MAX_MS;
  if (behind || timeout) {
    logEv('C', timeout, wantDir);                    // a = 1: від'їзд зупинено за тайм-аутом
    s_hold = true;                                   // поки тримають «туди» — не їдемо знову на стрічку
    s_block = 0;
  }
}

Drive safetyFilter(const Drive &wanted) {
  bool saw = s_lineSticky;
  s_lineSticky = false;
  int f = fwdOf(wanted);
  int wantDir = f > 0 ? 1 : f < 0 ? -1 : 0;
  static uint8_t prevOn = 0; static bool prevTape = false; static int prevWant = 0, prevBrake = 0;
  uint8_t onNow = s_onLine; bool tapeNow = s_tape;
  if (onNow != prevOn) { logEv('O', onNow, wantDir); prevOn = onNow; }
  if (tapeNow != prevTape) { logEv('T', tapeNow, wantDir); prevTape = tapeNow; }
  if (wantDir != prevWant) { logEv('W', wantDir, f); prevWant = wantDir; }
  wallUpdate(saw, wantDir);

  Drive out = wanted;
  if (s_hold && dot(wanted, s_hit) <= 0) s_hold = false; // відпустили — керування знову повне
  if (s_hold) out = removeAlong(out, s_hit);
  if (s_block) out = s_retreat;                           // автоматичний від'їзд, команди ігноруємо

  uint8_t brake = 0;
  uint16_t mm = telemetry.usMm;
  if (s_brakeOn && mm && millis() - telemetry.usMs < US_STALE_MS && mm < BRAKE_SLOW_MM) {
    int keep = mm <= BRAKE_STOP_MM ? 0 : (mm - BRAKE_STOP_MM) * 100 / (BRAKE_SLOW_MM - BRAKE_STOP_MM);
    brake = 100 - keep;
    if (fwdOf(out) > 0) out = scaleFwd(out, keep);
  }

  s_lastOut = out;                                 // реальний рух, не бажаний
  s_speedMmS = peakOf(out) * CAR_MAX_MM_S / 255;
  int brOn = brake >= 100;
  if (brOn != prevBrake) { logEv('B', brOn, wantDir); prevBrake = brOn; }
  s_blockPub = s_block;
  s_brakePub = brake;
  return out;
}

void safetySetWall(bool on) { s_wallOn = on; }
void safetySetBrake(bool on) { s_brakeOn = on; }

SafetyState safetyState() {
  return {s_wallOn, s_brakeOn, s_onLine, s_tape, s_blockPub, s_brakePub};
}
