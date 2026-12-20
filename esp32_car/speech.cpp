#include "speech.h"
#include "music.h"
#include <driver/i2s_pdm.h>
#include <Preferences.h>

extern "C" {
#include "src/sam/sam.h"
#include "src/sam/reciter.h"
#include "src/sam/SamData.h"
}

// Синтезатор тримає робочі таблиці тут (виділяємо лише на час фрази)
extern "C" { SamData *samdata = nullptr; }

static constexpr uint32_t SAMPLE_RATE = 22050;     // синтезатор видає рівно стільки
static constexpr size_t   CHUNK = 256;             // семплів за один запис у I2S

static uint8_t s_pin = 0;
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

static i2s_chan_handle_t s_tx = nullptr;
static int16_t s_buf[CHUNK];
static size_t s_n = 0;

static void flush() {
  if (!s_n) return;
  size_t done = 0;
  i2s_channel_write(s_tx, s_buf, s_n * sizeof(int16_t), &done, portMAX_DELAY);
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

static bool i2sStart() {
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  cc.auto_clear = true;                            // закінчились дані — тиша, а не повтор
  if (i2s_new_channel(&cc, &s_tx, nullptr) != ESP_OK) return false;
  i2s_pdm_tx_config_t pc = {
    .clk_cfg = I2S_PDM_TX_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
    .slot_cfg = I2S_PDM_TX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
    .gpio_cfg = { .clk = GPIO_NUM_NC, .dout = (gpio_num_t)s_pin, .invert_flags = { .clk_inv = false } },
  };
  if (i2s_channel_init_pdm_tx_mode(s_tx, &pc) != ESP_OK || i2s_channel_enable(s_tx) != ESP_OK) {
    i2s_del_channel(s_tx); s_tx = nullptr;
    return false;
  }
  return true;
}

static void i2sStop() {
  if (!s_tx) return;
  i2s_channel_disable(s_tx);
  i2s_del_channel(s_tx);
  s_tx = nullptr;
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
    for (size_t i = 0; i < CHUNK; i++) s_buf[i] = 0;               // хвіст тиші, щоб останній звук дограв
    s_n = CHUNK; flush();
  }
  delete samdata;
  samdata = nullptr;
}

static void speechTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    musicStop();
    vTaskDelay(pdMS_TO_TICKS(30));                 // задача музики встигає замовкнути
    musicReleasePin();
    if (i2sStart()) {
      say(s_text);
      i2sStop();
    }
    musicAttachPin();
    s_busy = false;
  }
}

void speechBegin(uint8_t pin, float volume) {
  s_pin = pin;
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
