#pragma once
#include <Arduino.h>
#if __has_include("secrets.h")
#include "secrets.h"          // Wi-Fi і паролі — з .env (tools/gen_secrets.sh), не в git
#else
#error "Немає secrets.h: cp .env.example .env, впишіть свої значення і запустіть tools/gen_secrets.sh"
#endif

// ---------- Піни ----------
constexpr uint8_t PIN_IR       = 4;    // ІЧ-приймач
constexpr uint8_t PIN_SERVO    = 25;   // серво
constexpr uint8_t PIN_BUZZER   = 33;   // пасивний зумер
constexpr uint8_t PIN_MOTOR_RX = 16;   // UART до плати моторів V2
constexpr uint8_t PIN_MOTOR_TX = 17;
constexpr uint8_t PIN_US_TRIG  = 13;   // ультразвук
constexpr uint8_t PIN_US_ECHO  = 14;
constexpr uint8_t PIN_LINE_L   = 35;   // датчик лінії (Trace Sensor), аналогові входи
constexpr uint8_t PIN_LINE_M   = 36;
constexpr uint8_t PIN_LINE_R   = 39;

// ---------- Датчики ----------
constexpr uint32_t SENSOR_PERIOD_MS = 2;    // датчик лінії — 500 разів/с
constexpr uint32_t US_PERIOD_MS     = 50;   // ультразвук — 20 разів/с (відлуння згасає ~30 мс)
constexpr uint16_t US_MIN_MM = 20, US_MAX_MM = 4000;

// ---------- Безпека (safety.h) ----------
// Віртуальна стіна: темна стрічка на підлозі (поперек дверей) — далі не їдемо.
// Канал «бачить стрічку», якщо сире значення по той бік LINE_THRESHOLD, що й темне.
// Заміряно: чорна матова ізострічка — 4095 (насичення), підлога ~3000, у темряві трохи більше.
constexpr uint16_t LINE_THRESHOLD  = 4050;   // стрічка насичує АЦП (4095), підлога в сутінках до ~3860
constexpr bool     LINE_DARK_HIGH  = true;   // true: на чорному значення більше, ніж на підлозі
constexpr uint8_t  LINE_DEBOUNCE   = 3;      // стільки замірів поспіль (по SENSOR_PERIOD_MS) — канал темний
// Шви ламінату (до 1 мм) теж темні. Стрічка — це ≥ LINE_MIN_CH темних каналів одночасно
// протягом ≥ LINE_MIN_MM шляху. Ізострічка 19 мм; надійніше дві смуги поруч (~4 см).
constexpr uint8_t  LINE_MIN_CH     = 2;
constexpr uint16_t LINE_MIN_MM     = 10;
constexpr uint16_t CAR_MAX_MM_S    = 700;    // приблизна швидкість на повній (255) — для оцінки шляху
// Наїхали на стрічку -> сам від'їжджає назад за неї, потім керування знову користувачу
constexpr int16_t  RETREAT_PWR       = 160;  // швидкість від'їзду, 0..255
constexpr uint32_t RETREAT_MARGIN_MS = 250;  // стільки ще їде після того, як стрічка лишилась позаду
// Датчик лінії спереду: заїхавши задом, машинка вже майже вся за стрічкою, тож після такого
// заїзду від'їжджає ще ~довжину корпусу (≈ 20 см на RETREAT_PWR). Підібрати, щоб корма опинилась у кімнаті.
constexpr uint32_t RETREAT_BACK_MARGIN_MS = 700;
constexpr uint32_t RETREAT_MAX_MS    = 3000; // запобіжник: довше не від'їжджає
constexpr int16_t  MOVE_MIN_PWR      = 40;   // слабша команда — вважаємо, що машинка стоїть
// Гальмо перед перешкодою (ультразвук спереду): з SLOW_MM сповільнюємось, з STOP_MM — вперед не їдемо
constexpr uint16_t BRAKE_SLOW_MM   = 400;
constexpr uint16_t BRAKE_STOP_MM   = 150;
constexpr uint32_t US_STALE_MS     = 200;    // старіший замір не враховуємо
// Стан після ввімкнення (на сторінці можна перемкнути)
constexpr bool SAFETY_WALL_DEFAULT  = true;
constexpr bool SAFETY_BRAKE_DEFAULT = true;
// Журнал подій безпеки в швидких метриках ("slog": хто, коли, які покази). Для налагодження:
// займає ~третину каналу машинка -> камера, тому зазвичай вимкнено.
constexpr bool SAFETY_LOG = false;

// ---------- Одометрія для карти (odometry.h) ----------
// Швидкість на 100% потужності і потужність, з якої колеса рушають. Заміряно ультразвуком
// перед стіною (2026-12-08, свіжі акумулятори): на 255 — ~360 мм/с, на 160 — ~235 мм/с.
// Тонке калібрування — на сервері (gateway/mapper.js).
constexpr uint16_t ODO_WHEEL_MM_S = 360;
constexpr uint8_t  ODO_STALL_PCT  = 36;
constexpr uint8_t  ODO_SAMPLES    = 16;       // буфер замірів ультразвуку (20/с)
constexpr uint8_t  ODO_SEND       = 10;       // скільки останніх у кожному пакеті (пакет — 5/с, тобто запас на 2 загублені)

// ---------- Машинка ----------
constexpr int      CAR_SPEED       = 255;  // 0..255
constexpr uint32_t MOVE_TIMEOUT_MS = 150;  // немає команди руху -> стоп

// ---------- Серво ----------
constexpr int SERVO_CENTER      = 90;
constexpr int SERVO_DEG_PER_SEC = 90;      // швидкість при утриманні 2/8

// ---------- Контролер PS3 (Bluetooth) ----------
// На цій ESP32 Bluetooth Classic і Wi-Fi одночасно працюють ненадійно (одна антена,
// мало пам'яті), тому або PS3, або власний Wi-Fi. Wi-Fi і сторінка тепер на модулі камери.
#define ENABLE_PS3 1

// ---------- Модуль камери (UART1) ----------
// Камера роздає веб-сторінку (відео + керування) і передає команди сюди по дроту,
// машинка відповідає метриками. Проводи: GPIO27 (TX) -> RX камери (IO16),
//                                        GPIO26 (RX) <- TX камери (IO15), GND спільний.
#define ENABLE_CAM_LINK 1
constexpr uint8_t  PIN_CAM_TX    = 27;
constexpr uint8_t  PIN_CAM_RX    = 26;
constexpr uint32_t CAM_LINK_BAUD = 115200;
constexpr uint32_t CAM_FAST_MS   = 200;     // мотори/серво/PS3 — 5 разів/с
constexpr uint32_t CAM_SLOW_MS   = 1000;    // пам'ять/CPU/задачі — 1 раз/с
constexpr uint32_t CAM_TRACKS_MS = 5000;       // список мелодій для плеєра на сторінці

// ---------- Wi-Fi і веб-сторінка на самій машинці ----------
// 0 = вимкнено (сторінка на модулі камери). 1 = як раніше: власна сторінка машинки,
// тоді ENABLE_PS3 краще поставити 0.
#define ENABLE_WIFI 0
// Якщо WIFI_STA_SSID порожній (або не вдалося під'єднатися за 10 с) — машинка
// створює власну мережу WIFI_AP_SSID, сторінка: http://192.168.4.1
// Якщо під'єдналася до роутера — http://192.168.0.230 (статична адреса нижче)
// або http://esp32-car.local.
constexpr const char *WIFI_AP_SSID  = "esp32-car";
constexpr const char *WIFI_AP_PASS  = SECRET_AP_PASS;   // мінімум 8 символів
constexpr const char *WIFI_STA_SSID = SECRET_WIFI_SSID;           // мережа роутера (необов'язково)
constexpr const char *WIFI_STA_PASS = SECRET_WIFI_PASS;
constexpr const char *WIFI_HOSTNAME = "esp32-car";
// Статична адреса в мережі роутера. {0,0,0,0} = отримати адресу автоматично (DHCP).
// Адреса має бути вільною і, бажано, поза діапазоном DHCP роутера.
constexpr uint8_t WIFI_STA_IP[4]      = {192, 168, 0, 230};
constexpr uint8_t WIFI_STA_GATEWAY[4] = {192, 168, 0, 1};
constexpr uint8_t WIFI_STA_SUBNET[4]  = {255, 255, 255, 0};
constexpr uint32_t METRICS_PERIOD_MS = 200;         // як часто надсилати метрики (5 разів/с)

// ---------- Налагодження ----------
// 1 = друкувати в Serial Monitor (115200) Bluetooth MAC при старті та події ІЧ-пульта.
// Працює лише з від'єднаною камерою (RX/TX).
#define DEBUG_SERIAL 0

// ---------- Зумер ----------
constexpr float BUZZER_DUTY = 0.02f;       // гучність: 0.5 = максимум; менше = тихіше і менший струм
