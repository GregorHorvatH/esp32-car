#include "odometry.h"
#include "config.h"

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static double s_f = 0, s_s = 0, s_r = 0;       // накопичений шлях, мм (номінал)
static Drive s_applied = {{0, 0, 0, 0}};
static uint32_t s_lastUs = 0;

struct Sample { int32_t f, s, r; uint16_t mm; };
static Sample s_ring[ODO_SAMPLES];
static uint32_t s_seq = 0;                      // номер наступного заміру

// Плата моторів подає на будь-яку ненульову команду 40..100% потужності (motors.cpp),
// а колесо рушає лише з ~ODO_STALL_PCT; далі швидкість росте приблизно лінійно.
static float wheelMmS(int16_t v) {
  if (!v) return 0;
  float pct = 40 + 60.0f * abs(v) / 255;
  float mm = pct <= ODO_STALL_PCT ? 0 : ODO_WHEEL_MM_S * (pct - ODO_STALL_PCT) / (100 - ODO_STALL_PCT);
  return v > 0 ? mm : -mm;
}

// Додати шлях від минулого виклику до now (під s_mux)
static void integrateLocked(uint32_t now) {
  if (s_lastUs) {
    float dt = (now - s_lastUs) * 1e-6f;
    if (dt > 0.1f) dt = 0.1f;                   // задача зависла — не вигадуємо зайвого шляху
    float w[4];
    for (int i = 0; i < 4; i++) w[i] = wheelMmS(s_applied.m[i]);
    // зворотне до mixDrive: m = {y+x+r, y-x+r, y-x-r, y+x-r}
    s_f += (w[0] + w[1] + w[2] + w[3]) / 4 * dt;
    s_s += (w[0] - w[1] - w[2] + w[3]) / 4 * dt;
    s_r += (w[0] + w[1] - w[2] - w[3]) / 4 * dt;
  }
  s_lastUs = now;
}

void odoDrive(const Drive &applied) {
  portENTER_CRITICAL(&s_mux);
  integrateLocked(micros());
  s_applied = applied;
  portEXIT_CRITICAL(&s_mux);
}

void odoSample(uint16_t mm) {
  portENTER_CRITICAL(&s_mux);
  integrateLocked(micros());
  Sample &x = s_ring[s_seq % ODO_SAMPLES];
  x.f = (int32_t)lround(s_f); x.s = (int32_t)lround(s_s); x.r = (int32_t)lround(s_r); x.mm = mm;
  s_seq++;
  portEXIT_CRITICAL(&s_mux);
}

void odoJson(JsonBuf &j) {
  Sample out[ODO_SAMPLES];
  uint32_t first, n;
  portENTER_CRITICAL(&s_mux);
  n = min<uint32_t>(s_seq, ODO_SEND);
  first = s_seq - n;
  for (uint32_t i = 0; i < n; i++) out[i] = s_ring[(first + i) % ODO_SAMPLES];
  portEXIT_CRITICAL(&s_mux);
  j.add(",\"od\":{\"n\":%lu,\"s\":[", (unsigned long)first);
  for (uint32_t i = 0; i < n; i++)
    j.add("%s[%ld,%ld,%ld,%u]", i ? "," : "", (long)out[i].f, (long)out[i].s, (long)out[i].r, out[i].mm);
  j.add("]}");
}
