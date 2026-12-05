#include "ir_nec.h"
#include "soc/gpio_reg.h"

// NEC: приймач видає LOW під час імпульсу. Міряємо час між сусідніми спадаючими фронтами:
//   заголовок 9 мс + 4.5 мс  = 13.5 мс
//   повтор    9 мс + 2.25 мс = 11.25 мс
//   біт «0»   0.56 + 0.56 мс = 1.125 мс
//   біт «1»   0.56 + 1.69 мс = 2.25 мс
// 32 біти, молодший біт першим: адреса, ~адреса, команда, ~команда.

static QueueHandle_t s_queue = nullptr;
static uint32_t s_pinMask = 0;
static volatile uint32_t s_lastFallUs = 0;
static volatile uint32_t s_data = 0;
static volatile int8_t   s_bit = -1;        // -1 = чекаємо заголовок
static volatile uint8_t  s_lastKey = 0;
static volatile uint32_t s_lastFrameUs = 0;

static void IRAM_ATTR onFall() {
  // ESP32 іноді спрацьовує на FALLING і при повільному зростаючому фронті.
  // Справжній спад = лінія зараз у LOW (імпульс NEC триває щонайменше 560 мкс).
  if (REG_READ(GPIO_IN_REG) & s_pinMask) return;

  uint32_t now = micros();
  uint32_t dt = now - s_lastFallUs;
  s_lastFallUs = now;

  BaseType_t woken = pdFALSE;

  if (dt > 12500 && dt < 14500) {           // заголовок нової посилки
    s_bit = 0;
    s_data = 0;
  } else if (dt > 10000 && dt < 12500) {    // код повтору
    s_bit = -1;
    if (s_lastKey && now - s_lastFrameUs < 200000) {
      s_lastFrameUs = now;
      IrEvent e{s_lastKey, true};
      xQueueSendFromISR(s_queue, &e, &woken);
    }
  } else if (s_bit >= 0) {                  // біти даних
    if (dt > 1900 && dt < 2600) {
      s_data |= (1UL << s_bit);
    } else if (!(dt > 800 && dt < 1500)) {
      s_bit = -1;                           // зіпсована посилка
      return;
    }
    s_bit = s_bit + 1;
    if (s_bit == 32) {
      s_bit = -1;
      uint8_t cmd = (s_data >> 16) & 0xFF;
      uint8_t inv = (s_data >> 24) & 0xFF;
      if ((cmd ^ inv) == 0xFF) {
        s_lastKey = cmd;
        s_lastFrameUs = now;
        IrEvent e{cmd, false};
        xQueueSendFromISR(s_queue, &e, &woken);
      }
    }
  }

  if (woken) portYIELD_FROM_ISR();
}

void irBegin(uint8_t pin, QueueHandle_t queue) {
  s_queue = queue;
  s_pinMask = 1UL << pin;                   // GPIO_IN_REG містить піни 0..31
  pinMode(pin, INPUT);
  attachInterrupt(digitalPinToInterrupt(pin), onFall, FALLING);
}
