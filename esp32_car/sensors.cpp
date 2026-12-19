#include "sensors.h"
#include "config.h"
#include "telemetry.h"
#include "safety.h"
#include "odometry.h"

// ---------- Ультразвук: тривалість імпульсу Echo міряємо перериванням, без очікування ----------
static volatile uint32_t s_echoStart = 0, s_echoUs = 0;
static volatile bool s_echoDone = false;

static void IRAM_ATTR echoIsr() {
  uint32_t t = micros();
  if (digitalRead(PIN_US_ECHO)) { s_echoStart = t; }
  else if (s_echoStart) { s_echoUs = t - s_echoStart; s_echoStart = 0; s_echoDone = true; }
}

static void usTrigger() {
  s_echoDone = false;
  s_echoStart = 0;
  digitalWrite(PIN_US_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_US_TRIG, LOW);
}

// звук ~343 м/с, туди й назад: мм = мкс * 0.1715
static uint16_t usResultMm() {
  if (!s_echoDone) return 0;                          // відлуння не повернулося (далеко або м'яке)
  uint32_t mm = s_echoUs * 1715 / 10000;
  return mm < US_MIN_MM || mm > US_MAX_MM ? 0 : (uint16_t)mm;
}

// ---------- Задача: лінія — кожні SENSOR_PERIOD_MS, ультразвук — кожні US_PERIOD_MS ----------
static void sensorsTask(void *) {
  const uint8_t linePins[3] = {PIN_LINE_L, PIN_LINE_M, PIN_LINE_R};
  const uint32_t usEvery = US_PERIOD_MS / SENSOR_PERIOD_MS;
  uint32_t n = 0;
  TickType_t last = xTaskGetTickCount();
  usTrigger();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(SENSOR_PERIOD_MS));
    uint16_t line[3];
    for (int i = 0; i < 3; i++) telemetry.line[i] = line[i] = analogRead(linePins[i]);
    safetyLineSample(line);
    if (++n % usEvery == 0) {
      uint16_t mm = usResultMm();
      telemetry.usMm = mm;
      telemetry.usMs = millis();
      odoSample(mm);                                  // замір + де машинка була — для карти
      usTrigger();
    }
  }
}

void sensorsBegin() {
  pinMode(PIN_US_TRIG, OUTPUT);
  digitalWrite(PIN_US_TRIG, LOW);
  pinMode(PIN_US_ECHO, INPUT);
  attachInterrupt(digitalPinToInterrupt(PIN_US_ECHO), echoIsr, CHANGE);
  analogReadResolution(12);                           // 0..4095
  xTaskCreatePinnedToCore(sensorsTask, "sensors", 2048, nullptr, 2, nullptr, 1);
}
