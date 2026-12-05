// Модуль камери машинки ACEBOTT QD001: відео + веб-сторінка керування.
// Команди зі сторінки передаються машинці по UART (link.h), метрики машинки — назад.
#include "config.h"
#include "camera_ctl.h"
#include "link.h"
#include "web.h"

void setup() {
#if DEBUG_SERIAL
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== esp32_camera ===");
#endif
  bool camOk = cameraBegin();
#if DEBUG_SERIAL
  Serial.printf("camera: %s, heap %u\n", camOk ? "ok" : "НЕ ЗНАЙДЕНО", (unsigned)ESP.getFreeHeap());
#endif
  if (!camOk) {                // коротко блимнути підсвіткою — сигнал проблеми
    pinMode(PIN_LIGHT, OUTPUT);
    for (int i = 0; i < 3; i++) { digitalWrite(PIN_LIGHT, HIGH); delay(60); digitalWrite(PIN_LIGHT, LOW); delay(200); }
  }
  linkBegin();
  webBegin();
#if DEBUG_SERIAL
  Serial.printf("ready: %s  (відео :81/stream), heap %u\n", webUrl().c_str(), (unsigned)ESP.getFreeHeap());
#endif
}

void loop() {
  vTaskDelete(nullptr);        // уся робота — у задачах
}
