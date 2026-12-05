#pragma once
#include <Arduino.h>

// Поточний стан машинки для метрик. Кожна задача пише лише свої поля,
// веб-модуль тільки читає. Поля дрібні (≤ 32 біти), тому окремий м'ютекс не потрібен.
struct Telemetry {
  volatile int16_t  motor[4];     // остання команда моторам, -255..255 (M1..M4)
  volatile int16_t  servoAngle;   // 0..180
  volatile int8_t   musicTrack;   // номер треку, -1 = тиша
  volatile uint8_t  horn;         // 1 — гуде гудок
  volatile uint8_t  irKey;        // остання клавіша ІЧ-пульта
  volatile uint32_t irMs;         // millis() останньої клавіші, 0 = ще не було
  volatile uint16_t line[3];      // датчик лінії L, M, R — сирі 0..4095
  volatile uint16_t usMm;         // ультразвук, мм; 0 = немає відлуння
  volatile uint32_t usMs;         // millis() останнього заміру
};

extern Telemetry telemetry;
