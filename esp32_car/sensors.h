#pragma once
#include <Arduino.h>

// Датчики, що вже стоять на машинці (схема ACEBOTT-ESP32 Car Shield V2.0):
//   ультразвук  Trig GPIO13, Echo GPIO14, живлення 5V
//   датчик лінії (Trace Sensor, 3 канали) L GPIO35, M GPIO36, R GPIO39 — аналогові входи ADC1
//
// Сирі покази йдуть у telemetry; кожен замір ультразвуку разом із пройденим шляхом — у odometry.h (для карти).
void sensorsBegin();
