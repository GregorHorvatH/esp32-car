#include "synth.h"
#include "pcm_out.h"
#include "music.h"
#include "song_data.h"

static constexpr size_t BLOCK = 256;               // семплів за один запис (~11,6 мс)
static constexpr int TONAL = 4;

// Тембр і гучність голосів: шпаруватість прямокутника (частка періоду) і рівень у суміші
static constexpr float DUTY[TONAL]  = { 0.25f, 0.5f, 0.125f, 0.5f };   // мелодія, бас, піано, хор
static constexpr float LEVEL[TONAL] = { 1.0f, 0.55f, 0.4f, 0.3f };
// Згасання за семпл: швидко до «тримання», після кінця ноти — коротке відпускання
static constexpr float SUSTAIN[TONAL] = { 0.7f, 0.6f, 0.25f, 0.8f };
static constexpr float DECAY = 0.9995f;            // ~90 мс до рівня тримання
static constexpr float RELEASE = 0.997f;           // ~15 мс після кінця ноти

struct Tone { uint32_t phase, inc, duty; float amp, peak, sus; uint32_t end; };
static Tone s_tone[TONAL];
// «бочка»: тон, що швидко падає по висоті; шум — малий барабан, хет, тарілка
static uint32_t s_kPhase = 0;
static float s_kFreq = 0, s_kAmp = 0;
static float s_nAmp = 0, s_nDecay = 0, s_nHp = 0, s_nPrev = 0;
static uint16_t s_lfsr = 0xACE1;

static float s_gain = 2.0f;
static float s_hpX = 0, s_hpY = 0;                 // фільтр басу, як у мови: зумер його не грає
static TaskHandle_t s_task = nullptr;
static volatile bool s_playing = false, s_stop = false, s_skip = false;
static volatile uint8_t s_mute = 0;               // біт = канал вимкнено: 0..3 тональні, 4 бочка, 5 шум
static volatile int s_song = 0;                   // поточна пісня плейліста (SONGS у song_data.h)
// Чому пісня зупинилась востаннє (для діагностики, у JSON "why"):
// 0 — ще не грала, 1 — дограла, 2 — зупинили (кнопка, мелодія, фраза), 3 — вихід не приймав звук, 4 — вихід не відкрився
static volatile uint8_t s_why = 0;
static int16_t s_buf[BLOCK];

static uint32_t incFor(float hz) { return (uint32_t)(hz * 4294967296.0f / PCM_RATE); }

// Прямокутник без аліасингу (PolyBLEP): перепади згладжено на один семпл. Пораховані «в лоб» вони
// при 22 050 семплів/с дають паразитні нерівні призвуки — на зумері це чути як шипіння й «бруд».
static inline float blep(float t, float dt) {
  if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
  if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
  return 0.0f;
}
static inline float pulse(uint32_t phase, uint32_t inc, uint32_t duty) {
  const float k = 1.0f / 4294967296.0f;
  float t = phase * k, dt = inc * k;
  float y = phase < duty ? 1.0f : -1.0f;
  y += blep(t, dt);
  y -= blep((uint32_t)(phase - duty) * k, dt);
  return y;
}
static float midiHz(int n) { return 440.0f * powf(2.0f, (n - 69) / 12.0f); }

static void startEvent(const SongEv &e, uint32_t now) {
  uint8_t v = e.vv & 15;
  float vel = ((e.vv >> 4) + 1) / 16.0f;
  if (v < TONAL) {
    Tone &t = s_tone[v];
    t.inc = incFor(midiHz(e.note));
    t.duty = (uint32_t)(DUTY[v] * 4294967295.0f);
    t.peak = LEVEL[v] * vel;
    t.sus = t.peak * SUSTAIN[v];
    t.amp = t.peak;
    t.end = now + (uint32_t)((uint64_t)e.len * PCM_RATE / 1000);
  } else if (v == 4) {                             // бочка / томи
    s_kFreq = midiHz(e.note) * 4;
    s_kAmp = 0.9f * vel;
  } else {                                         // 1 малий, 2 хет, 3 тарілка
    // хет і тарілка — білий шум, на зумері звучить як шипіння: тихо й коротко
    static const float lvl[4] = { 0, 0.5f, 0.12f, 0.15f };
    static const float dec[4] = { 0, 0.9996f, 0.998f, 0.9997f };     // ~100 мс, ~20 мс, ~150 мс
    s_nAmp = lvl[e.note & 3] * vel;
    s_nDecay = dec[e.note & 3];
    s_nHp = e.note == 1 ? 0.3f : 0.9f;             // хет і тарілка — лише верхні частоти шуму
  }
}

static float sample(uint32_t now, float hornHz) {
  float mix = 0;
  const uint8_t mute = s_mute;
  for (int v = 0; v < TONAL; v++) {
    Tone &t = s_tone[v];
    if (t.amp < 0.001f) continue;
    if (now >= t.end) t.amp *= RELEASE;
    else if (t.amp > t.sus) t.amp = t.sus + (t.amp - t.sus) * DECAY;
    t.phase += t.inc;
    if (!(mute & (1 << v))) mix += pulse(t.phase, t.inc, t.duty) * t.amp;
  }
  if (s_kAmp > 0.001f) {
    uint32_t inc = incFor(s_kFreq);
    s_kPhase += inc;
    s_kFreq = max(55.0f, s_kFreq * 0.9997f);
    s_kAmp *= 0.9993f;
    if (!(mute & 16)) mix += pulse(s_kPhase, inc, 0x80000000u) * s_kAmp;
  }
  if (s_nAmp > 0.001f) {
    s_lfsr = (s_lfsr >> 1) ^ (-(s_lfsr & 1) & 0xB400u);
    float n = (s_lfsr & 1) ? 1.0f : -1.0f;
    float hp = n - s_nHp * s_nPrev;                // грубий фільтр: шум «яскравіший»
    s_nPrev = n;
    if (!(mute & 32)) mix += hp * 0.6f * s_nAmp;
    s_nAmp *= s_nDecay;
  }
  if (hornHz > 0) {                                // гудок поверх пісні
    static uint32_t hp = 0;
    uint32_t inc = incFor(hornHz);
    hp += inc;
    mix += pulse(hp, inc, 0x80000000u) * 1.2f;
  }
  s_hpY = 0.92f * (s_hpY + mix - s_hpX);
  s_hpX = mix;
  return tanhf(s_hpY * s_gain * 0.5f);   // стелю (PCM_CEIL) множить play()
}

// Позиція в поточній пісні
static uint32_t s_now, s_idx, s_evAt;
static uint64_t s_evMs;

static void rewind() {
  memset(s_tone, 0, sizeof(s_tone));
  s_kAmp = s_nAmp = 0;
  s_hpX = s_hpY = 0;
  s_now = s_idx = 0;
  s_evMs = SONGS[s_song].ev[0].dt;
  s_evAt = (uint32_t)(s_evMs * PCM_RATE / 1000);
}

// Грає поточну пісню до кінця, зупинки чи переходу на іншу (s_skip)
static void play() {
  const Song &sg = SONGS[s_song];
  const uint32_t endAt = (uint32_t)((uint64_t)(sg.ms + 500) * PCM_RATE / 1000);
  const float ceil = PCM_CEIL * 32000.0f;
  while (!s_stop && !s_skip && s_now < endAt) {
    float hornHz = 0;
    if (musicHornHeld()) hornHz = (millis() / 25) & 1 ? 466.0f : 392.0f;
    for (size_t i = 0; i < BLOCK; i++, s_now++) {
      while (s_idx < sg.len && s_evAt <= s_now) {
        startEvent(sg.ev[s_idx], s_now);
        if (++s_idx < sg.len) { s_evMs += sg.ev[s_idx].dt; s_evAt = (uint32_t)(s_evMs * PCM_RATE / 1000); }
      }
      s_buf[i] = (int16_t)(sample(s_now, hornHz) * ceil);
    }
    if (!pcmWrite(s_buf, BLOCK)) { s_why = 3; s_stop = true; return; }   // вихід завис — не тримаємо його
  }
  if (s_stop) s_why = 2;
  else if (!s_skip) s_why = 1;
}

// Плейліст: пісні йдуть одна за одною; після останньої — тиша (наступний запуск — з першої)
static void synthTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    s_stop = false;
    if (!pcmOpen()) { s_why = 4; s_playing = false; continue; }
    for (;;) {
      s_skip = false;
      rewind();
      play();
      if (s_stop) break;
      if (s_skip) continue;                        // перейшли на іншу пісню (s_song уже змінено)
      if (s_song + 1 >= SONG_COUNT) { s_song = 0; break; }
      s_song = s_song + 1;
    }
    pcmClose();
    s_playing = false;
  }
}

void synthBegin(float gain) {
  s_gain = gain;
  xTaskCreatePinnedToCore(synthTask, "synth", 4096, nullptr, 2, &s_task, 1);
}

static void select(int n) {
  s_song = (n % SONG_COUNT + SONG_COUNT) % SONG_COUNT;
  if (s_playing) s_skip = true;                    // грає — одразу перейти
}

void synthPlay(int n) {
  if (!s_task) return;
  if (n >= 0) select(n);
  if (s_playing) return;
  s_playing = true;
  xTaskNotifyGive(s_task);
}

void synthToggle() {
  if (s_playing) s_stop = true;
  else synthPlay();
}

void synthNext() { select(s_song + 1); }
void synthPrev() { select(s_song - 1); }
void synthStop() { if (s_playing) s_stop = true; }
bool synthPlaying() { return s_playing; }
void synthMute(uint8_t mask) { s_mute = mask & 63; }
uint8_t synthMuted() { return s_mute; }
uint8_t synthStopReason() { return s_why; }
int synthSong() { return s_song; }
int synthSongCount() { return SONG_COUNT; }
uint32_t synthPosMs() { return s_playing ? (uint32_t)((uint64_t)s_now * 1000 / PCM_RATE) : 0; }
const char *synthTitle(int n) { return SONGS[(n % SONG_COUNT + SONG_COUNT) % SONG_COUNT].title; }
uint32_t synthLenMs(int n) { return SONGS[(n % SONG_COUNT + SONG_COUNT) % SONG_COUNT].ms; }
