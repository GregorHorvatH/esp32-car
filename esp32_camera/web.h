#pragma once
#include <Arduino.h>

// Веб-сторінка машинки, яку тепер роздає камера.
//   * Wi-Fi: роутер (статична адреса) або власна точка доступу — див. config.h
//   * порт 80: файли сторінки з LittleFS + WebSocket /ws
//       - команди керування (D/S/C/M/X) пересилаються машинці по UART
//       - команди камери: "L 0..255" підсвітка, "R n" роздільність (framesize_t),
//         "V" догори дриґом, "H" дзеркально
//       - метрики камери + останні метрики машинки (JSON) кожні METRICS_PERIOD_MS
//   * порт 81: відео MJPEG  http://<адреса>:81/stream  (до STREAM_MAX_CLIENTS глядачів)
void webBegin();
String webUrl();
