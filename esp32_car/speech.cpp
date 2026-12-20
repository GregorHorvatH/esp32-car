#include "speech.h"
#include "pcm_out.h"
#include "synth.h"
#include <Preferences.h>

extern "C" {
#include "src/sam/sam.h"
#include "src/sam/reciter.h"
#include "src/sam/SamData.h"
}

// Синтезатор тримає робочі таблиці тут (виділяємо лише на час фрази)
extern "C" { SamData *samdata = nullptr; }

static constexpr size_t CHUNK = 256;               // семплів за один запис (синтезатор видає 22 050/с)

// Голос (зберігається у флеші): параметри SAM і підсилення. Змінюються зі сторінки командою "TV".
static SpeechVoice s_voice = { 72, 64, 128, 128, 8 };
static Preferences s_prefs;
// Обробка звуку під зумер: фільтр прибирає бас (зумер його не відтворює, а гучність він займає),
// далі підсилення і м'яке обмеження (tanh) замість жорсткого обрізання — склади не зливаються в шум.
static constexpr float HP_ALPHA = 0.92f;          // фільтр верхніх частот ~300 Гц при 22 050 Гц
static float s_hpX = 0, s_hpY = 0;
static TaskHandle_t s_task = nullptr;
static char s_text[128];
static volatile bool s_busy = false;

static int16_t s_buf[CHUNK];
static size_t s_n = 0;

static void flush() {
  pcmWrite(s_buf, s_n);
  s_n = 0;
}

// Синтезатор віддає 8-бітні семпли без знака по одному
static void onSample(void *, unsigned char b) {
  float x = ((int)b - 128) / 128.0f;
  s_hpY = HP_ALPHA * (s_hpY + x - s_hpX);
  s_hpX = x;
  s_buf[s_n++] = (int16_t)(tanhf(s_hpY * s_voice.gain) * 32000.0f);
  if (s_n == CHUNK) flush();
}

static void say(const char *text) {
  // як у ESP8266SAM::Say (Earle F. Philhower, GPLv3): великі літери, «[» — кінець для перекладу в фонеми
  char input[256];
  size_t len = strnlen(text, 200);
  for (size_t i = 0; i < len; i++) input[i] = toupper((unsigned char)text[i]);
  input[len] = 0;
  strncat(input, "[", sizeof(input) - len - 1);

  samdata = new (std::nothrow) SamData;
  if (!samdata) return;
  SetSpeed(s_voice.speed); SetPitch(s_voice.pitch); SetThroat(s_voice.throat); SetMouth(s_voice.mouth);
  s_hpX = s_hpY = 0;
  EnableSingmode(0);
  if (TextToPhonemes(input)) {
    SetInput(input);
    s_n = 0;
    SAMMain(onSample, nullptr);
    flush();
  }
  delete samdata;
  samdata = nullptr;
}

static void speechTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    synthStop();                                   // фраза перебиває пісню
    if (pcmOpen()) {
      say(s_text);
      pcmClose();
    }
    s_busy = false;
  }
}

void speechBegin(float volume) {
  s_voice.gain = (uint8_t)constrain((int)volume, 1, 16);
  s_prefs.begin("speech", false);
  if (s_prefs.isKey("v")) s_prefs.getBytes("v", &s_voice, sizeof(s_voice));
  xTaskCreatePinnedToCore(speechTask, "speech", 6144, nullptr, 1, &s_task, 1);
}

bool speechSay(const char *text) {
  if (!s_task || s_busy) return false;
  while (*text == ' ') text++;
  if (!*text) return false;
  strlcpy(s_text, text, sizeof(s_text));
  s_busy = true;
  xTaskNotifyGive(s_task);
  return true;
}

bool speechBusy() { return s_busy; }

void speechSetVoice(const SpeechVoice &v) {
  s_voice.speed  = constrain(v.speed, 20, 200);
  s_voice.pitch  = constrain(v.pitch, 10, 200);
  s_voice.throat = constrain(v.throat, 40, 250);
  s_voice.mouth  = constrain(v.mouth, 40, 250);
  s_voice.gain   = constrain(v.gain, 1, 16);
  s_prefs.putBytes("v", &s_voice, sizeof(s_voice));
}

const SpeechVoice &speechVoice() { return s_voice; }
