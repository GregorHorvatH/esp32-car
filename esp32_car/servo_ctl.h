#pragma once
#include <Arduino.h>

// Серво через периферію MCPWM (50 Гц, імпульс 544..2400 мкс).
// Нове значення ставиться миттєво й застосовується з наступного періоду —
// на відміну від ledcWrite() в ядрі 4.x, яке блокує задачу ~37 мс.
bool servoBegin(uint8_t pin);
void servoWrite(int angle);   // 0..180
