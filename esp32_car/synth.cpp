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
static volatile bool s_playing = false, s_stop = false;
static int16_t s_buf[BLOCK];

static uint32_t incFor(float hz) { return (uint32_t)(hz * 4294967296.0f / PCM_RATE); }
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
    static const float lvl[4] = { 0, 0.6f, 0.3f, 0.35f };
    static const float dec[4] = { 0, 0.9996f, 0.9988f, 0.99985f };   // ~100 мс, ~35 мс, ~300 мс
    s_nAmp = lvl[e.note & 3] * vel;
    s_nDecay = dec[e.note & 3];
    s_nHp = e.note == 1 ? 0.3f : 0.9f;             // хет і тарілка — лише верхні частоти шуму
  }
}

static float sample(uint32_t now, float hornHz) {
  float mix = 0;
  for (int v = 0; v < TONAL; v++) {
    Tone &t = s_tone[v];
    if (t.amp < 0.001f) continue;
    if (now >= t.end) t.amp *= RELEASE;
    else if (t.amp > t.sus) t.amp = t.sus + (t.amp - t.sus) * DECAY;
    t.phase += t.inc;
    mix += t.phase < t.duty ? t.amp : -t.amp;
  }
  if (s_kAmp > 0.001f) {
    s_kPhase += incFor(s_kFreq);
    s_kFreq = max(55.0f, s_kFreq * 0.9997f);
    s_kAmp *= 0.9993f;
    mix += (s_kPhase >> 31) ? s_kAmp : -s_kAmp;
  }
  if (s_nAmp > 0.001f) {
    s_lfsr = (s_lfsr >> 1) ^ (-(s_lfsr & 1) & 0xB400u);
    float n = (s_lfsr & 1) ? 1.0f : -1.0f;
    float hp = n - s_nHp * s_nPrev;                // грубий фільтр: шум «яскравіший»
    s_nPrev = n;
    mix += hp * 0.6f * s_nAmp;
    s_nAmp *= s_nDecay;
  }
  if (hornHz > 0) {                                // гудок поверх пісні
    static uint32_t hp = 0;
    hp += incFor(hornHz);
    mix += (hp >> 31) ? 1.2f : -1.2f;
  }
  s_hpY = 0.92f * (s_hpY + mix - s_hpX);
  s_hpX = mix;
  return tanhf(s_hpY * s_gain * 0.5f);
}

static void play() {
  memset(s_tone, 0, sizeof(s_tone));
  s_kAmp = s_nAmp = 0;
  s_hpX = s_hpY = 0;
  uint32_t now = 0, idx = 0;
  uint64_t evMs = SONG[0].dt;
  uint32_t evAt = (uint32_t)(evMs * PCM_RATE / 1000);
  const uint32_t endAt = (uint32_t)((uint64_t)(SONG_MS + 500) * PCM_RATE / 1000);
  while (!s_stop && now < endAt) {
    float hornHz = 0;
    if (musicHornHeld()) hornHz = (millis() / 25) & 1 ? 466.0f : 392.0f;
    for (size_t i = 0; i < BLOCK; i++, now++) {
      while (idx < SONG_LEN && evAt <= now) {
        startEvent(SONG[idx], now);
        if (++idx < SONG_LEN) { evMs += SONG[idx].dt; evAt = (uint32_t)(evMs * PCM_RATE / 1000); }
      }
      s_buf[i] = (int16_t)(sample(now, hornHz) * 32000.0f);
    }
    pcmWrite(s_buf, BLOCK);
  }
}

static void synthTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    s_stop = false;
    if (pcmOpen()) {
      play();
      pcmClose();
    }
    s_playing = false;
  }
}

void synthBegin(float gain) {
  s_gain = gain;
  xTaskCreatePinnedToCore(synthTask, "synth", 4096, nullptr, 2, &s_task, 1);
}

void synthToggle() {
  if (!s_task) return;
  if (s_playing) { s_stop = true; return; }
  s_playing = true;
  xTaskNotifyGive(s_task);
}

void synthStop() { if (s_playing) s_stop = true; }
bool synthPlaying() { return s_playing; }
