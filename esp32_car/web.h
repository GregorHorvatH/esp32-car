#pragma once
#include <Arduino.h>

// Веб-сторінка з метриками.
//   * Wi-Fi: роутер (WIFI_STA_SSID) або власна точка доступу (WIFI_AP_SSID) — див. config.h
//   * HTTP-сервер ESP-IDF (власна задача на ядрі 0): файли сторінки з LittleFS
//     (теки data/; якщо поруч є файл .gz — віддається стиснена версія)
//   * WebSocket /ws: метрики у JSON кожні METRICS_PERIOD_MS усім відкритим сторінкам
//   * задача "metrics" (ядро 1) збирає метрики лише коли є хоч один глядач
//
// Викликати наприкінці setup(), після gamepadBegin().
void webBegin();

// Адреса сторінки, напр. "http://192.168.4.1"
String webUrl();
