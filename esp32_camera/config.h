#pragma once
#include <Arduino.h>
#if __has_include("secrets.h")
#include "secrets.h"          // Wi-Fi і паролі — з .env (tools/gen_secrets.sh), не в git
#else
#error "Немає secrets.h: cp .env.example .env, впишіть свої значення і запустіть tools/gen_secrets.sh"
#endif
#include <esp_camera.h>

// Модуль камери машинки (ACEBOTT, ESP32-D0WD-V3, сенсор OV3660, без PSRAM, флеш 8 МБ).
// Arduino IDE: Board "ESP32 Dev Module", Flash Size 8MB,
//              Partition Scheme "8M with spiffs (3MB APP/1.5MB SPIFFS)", PSRAM Disabled.

// ---------- Wi-Fi і веб-сторінка ----------
// Під'єднується до роутера зі статичною адресою; якщо не вдалося за 10 с —
// створює власну мережу WIFI_AP_SSID (сторінка: http://192.168.4.1).
constexpr const char *WIFI_STA_SSID = SECRET_WIFI_SSID;
constexpr const char *WIFI_STA_PASS = SECRET_WIFI_PASS;
constexpr const char *WIFI_AP_SSID  = "esp32-car";
constexpr const char *WIFI_AP_PASS  = SECRET_AP_PASS;   // мінімум 8 символів
constexpr const char *WIFI_HOSTNAME = "esp32-car";
constexpr uint8_t WIFI_STA_IP[4]      = {192, 168, 0, 230};   // {0,0,0,0} = DHCP
constexpr uint8_t WIFI_STA_GATEWAY[4] = {192, 168, 0, 1};
constexpr uint8_t WIFI_STA_SUBNET[4]  = {255, 255, 255, 0};
constexpr uint32_t METRICS_PERIOD_MS = 200;          // метрики на сторінку 5 разів/с

// ---------- Камера ----------
// Без PSRAM кадр живе у звичайній пам'яті, а драйвер виділяє буфер «з запасом»: ширина × висота / 5.
// Під VGA (640x480) це ~61 КБ — і тоді Wi-Fi не вистачає пам'яті: потік зависає з першого кадру
// (перевірено двічі, вдруге — вже зі скороченими метриками).
// Тому буфер виділяємо під HVGA (~30 КБ), а вибрати можна й VGA: справжній JPEG 640x480 — 5–15 КБ,
// він поміщається. Кадр, що не влазить (дуже деталізована сцена), драйвер просто пропускає.
constexpr framesize_t CAMERA_BUF_FRAMESIZE = FRAMESIZE_HVGA;   // під цей розмір виділяється буфер
constexpr framesize_t CAMERA_MAX_FRAMESIZE = FRAMESIZE_VGA;    // найбільший, який можна вибрати
constexpr framesize_t CAMERA_START_FRAMESIZE = FRAMESIZE_HVGA;
constexpr int CAMERA_FB_COUNT = 1;                   // буферів кадру (2 — безперервна зйомка)
constexpr int CAMERA_JPEG_QUALITY = 12;              // 10 = краще/більше, 30 = гірше/менше
constexpr uint8_t PIN_LIGHT = 4;                     // світлодіод-підсвітка на платі

// ---------- Зв'язок з машинкою (UART) ----------
// Камера RX=IO16 <- TX машинки (GPIO27), камера TX=IO15 -> RX машинки (GPIO26).
// IO16 вільний, бо PSRAM на цьому модулі немає. IO13/IO14 не використовуємо: біля них болт кріплення.
constexpr uint8_t  PIN_LINK_RX = 16;
constexpr uint8_t  PIN_LINK_TX = 15;
constexpr uint32_t LINK_BAUD   = 115200;
constexpr uint32_t CAR_OTA_BAUD = 921600;            // швидкість на час оновлення машинки
constexpr uint32_t LINK_TIMEOUT_MS = 1500;           // немає даних від машинки довше — "не на зв'язку"

// ---------- Прошивка по Wi-Fi (OTA) ----------
// tools/ota_camera.sh — заливає прошивку без USB. Пароль потрібен, щоб чужий у мережі не перепрошив камеру.
constexpr const char *OTA_PASSWORD = SECRET_OTA_PASSWORD;

// ---------- Налагодження ----------
#define DEBUG_SERIAL 0   // 1 = друкувати в Serial (USB камери, 115200)
