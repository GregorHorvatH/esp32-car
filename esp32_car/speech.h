#pragma once
#include <Arduino.h>

// Синтез мови SAM (англійська, голос як у Commodore 64) на зумері машинки.
// Звук іде на пін зумера через I2S у режимі PDM: потік бітів ~2,8 МГц, а зумер сам
// згладжує його у звук. На час фрази мелодія зупиняється, пін забирається в LEDC зумера
// і повертається після. Синтезатор — esp32_car/src/sam (ESP8266SAM, GPLv3).
// Голос SAM: швидкість (більше — повільніше), висота (менше — вище), «горло», «рот», підсилення 1..16
struct SpeechVoice { uint8_t speed, pitch, throat, mouth, gain; };

void speechBegin(uint8_t pin, float volume);   // volume — підсилення за замовчуванням (до першого налаштування)
void speechSetVoice(const SpeechVoice &v);      // і зберегти у флеш
const SpeechVoice &speechVoice();
bool speechSay(const char *text);   // у черзі вже є фраза — false; до 120 символів
bool speechBusy();
