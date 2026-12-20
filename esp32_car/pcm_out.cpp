#include "pcm_out.h"
#include "music.h"
#include <driver/i2s_pdm.h>

static uint8_t s_pin = 0;
static SemaphoreHandle_t s_lock = nullptr;
static i2s_chan_handle_t s_tx = nullptr;

void pcmBegin(uint8_t pin) {
  s_pin = pin;
  s_lock = xSemaphoreCreateMutex();
}

bool pcmOpen() {
  if (!s_lock) return false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  musicSilence();
  vTaskDelay(pdMS_TO_TICKS(30));                   // задача мелодій встигає замовкнути
  musicReleasePin();
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  cc.auto_clear = true;                            // закінчились дані — тиша, а не повтор
  if (i2s_new_channel(&cc, &s_tx, nullptr) == ESP_OK) {
    i2s_pdm_tx_config_t pc = {
      .clk_cfg = I2S_PDM_TX_CLK_DEFAULT_CONFIG(PCM_RATE),
      .slot_cfg = I2S_PDM_TX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
      .gpio_cfg = { .clk = GPIO_NUM_NC, .dout = (gpio_num_t)s_pin, .invert_flags = { .clk_inv = false } },
    };
    if (i2s_channel_init_pdm_tx_mode(s_tx, &pc) == ESP_OK && i2s_channel_enable(s_tx) == ESP_OK) return true;
    i2s_del_channel(s_tx);
    s_tx = nullptr;
  }
  musicAttachPin();
  xSemaphoreGive(s_lock);
  return false;
}

bool pcmWrite(const int16_t *buf, size_t n) {
  if (!s_tx || !n) return false;
  // Дописуємо до кінця, але не довше ~2 с: якщо I2S не тактується, звук не має зависнути назавжди
  const uint8_t *p = (const uint8_t *)buf;
  size_t left = n * sizeof(int16_t);
  for (int tries = 0; left && tries < 10; tries++) {
    size_t done = 0;
    esp_err_t e = i2s_channel_write(s_tx, p, left, &done, pdMS_TO_TICKS(200));
    p += done; left -= done;
    if (e != ESP_OK && e != ESP_ERR_TIMEOUT) break;
  }
  return left == 0;
}

void pcmClose() {
  if (!s_tx) return;
  static const int16_t silence[256] = {};          // останній звук дограє, а не обріжеться
  pcmWrite(silence, 256);
  i2s_channel_disable(s_tx);
  i2s_del_channel(s_tx);
  s_tx = nullptr;
  musicAttachPin();
  xSemaphoreGive(s_lock);
}
