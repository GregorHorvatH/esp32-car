#pragma once
#include <Arduino.h>

// Мінімальний декодер ІЧ-протоколу NEC (17-клавішний пульт машинки).
// Значення — байт команди NEC.
enum IrKey : uint8_t {
  KEY_UP = 0x46, KEY_DOWN = 0x15, KEY_LEFT = 0x44, KEY_RIGHT = 0x43, KEY_OK = 0x40,
  KEY_1 = 0x16, KEY_2 = 0x19, KEY_3 = 0x0D, KEY_4 = 0x0C, KEY_5 = 0x18,
  KEY_6 = 0x5E, KEY_7 = 0x08, KEY_8 = 0x1C, KEY_9 = 0x5A, KEY_0 = 0x52,
  KEY_STAR = 0x42, KEY_HASH = 0x4A,
};

struct IrEvent {
  uint8_t key;     // IrKey
  bool repeat;     // true = клавішу утримують (повтор), false = нове натискання
};

// Запускає приймач: події кладуться в чергу IrEvent.
// Повтор приходить приблизно кожні 110 мс, поки клавішу тримають.
void irBegin(uint8_t pin, QueueHandle_t queue);
