// Машинка на ESP32 (плата моторів V2) — керування з ІЧ-пульта і контролера PS3.
//
// ІЧ-пульт:
//   ▲ ▼        вперед / назад
//   ◀ ▶        розворот на місці
//   1 / 3      зсув боком уліво / вправо
//   2 / 8      серво вгору / вниз (утримувати)
//   5          серво в центр
//   *          музика: грати / наступний трек
//   #          музика: стоп
//
// Контролер PS3 — див. gamepad.h (ENABLE_PS3 у config.h)
// Веб-сторінка з відео — на модулі камери (../esp32_camera), команди приходять по UART: cam_link.h
// Власна сторінка машинки (без PS3) — web.h, вмикається ENABLE_WIFI
//
// Плата: ESP32 Dev Module, Partition Scheme: Huge APP (3MB No OTA/1MB SPIFFS). Перед прошивкою від'єднайте модуль камери від RX/TX.

#include "config.h"
#include "controls.h"
#include "ir_nec.h"
#include "motors.h"
#include "servo_ctl.h"
#include "music.h"
#include "speech.h"
#include "synth.h"
#include "pcm_out.h"
#include "gamepad.h"
#include "telemetry.h"
#include "web.h"
#include "cam_link.h"
#include "sensors.h"
#include "safety.h"

Telemetry telemetry = {{0, 0, 0, 0}, SERVO_CENTER, -1, 0, 0};

QueueHandle_t irQueue;      // ІЧ-декодер -> irTask
QueueHandle_t driveQueue;   // пульт / геймпад -> motorTask

volatile int servoDir = 0;               // -1, 0, +1
volatile TickType_t servoLastCmd = 0;
volatile bool servoCenterReq = false;
volatile int servoGotoReq = -1;           // кут, куди плавно поїхати (-1 — немає запиту)

// ---------- Спільні команди (controls.h) ----------
static volatile bool motorsLocked = false;

void driveCommand(const Drive &d) {
  xQueueOverwrite(driveQueue, motorsLocked ? &DRIVE_STOP : &d);
}

void motorsLock(bool locked) {
  motorsLocked = locked;
  if (locked) xQueueOverwrite(driveQueue, &DRIVE_STOP);
}

void servoNudge(int dir) {
  servoDir = dir > 0 ? +1 : -1;
  servoLastCmd = xTaskGetTickCount();
}

void servoCenter() {
  servoCenterReq = true;
}

void servoGoto(int angle) {
  servoGotoReq = constrain(angle, 0, 180);
}

// ---------- Задача: клавіші ІЧ-пульта ----------
Move keyToMove(uint8_t key) {
  switch (key) {
    case KEY_UP:    return MOVE_FORWARD;
    case KEY_DOWN:  return MOVE_BACKWARD;
    case KEY_LEFT:  return MOVE_ROTATE_CCW;
    case KEY_RIGHT: return MOVE_ROTATE_CW;
    case KEY_1:     return MOVE_LEFT;
    case KEY_3:     return MOVE_RIGHT;
    default:        return MOVE_STOP;
  }
}

void irTask(void *) {
  IrEvent e;
  for (;;) {
    if (xQueueReceive(irQueue, &e, portMAX_DELAY) != pdTRUE) continue;
#if DEBUG_SERIAL
    static uint32_t lastMs = 0;
    uint32_t nowMs = millis();
    Serial.printf("IR key=0x%02X %s  +%lu ms\n", e.key, e.repeat ? "repeat" : "PRESS ", nowMs - lastMs);
    lastMs = nowMs;
#endif
    telemetry.irKey = e.key;
    telemetry.irMs  = millis();

    Move m = keyToMove(e.key);
    if (m != MOVE_STOP) {
      driveCommand(moveToDrive(m, CAR_SPEED));
      continue;
    }

    switch (e.key) {
      case KEY_2: servoNudge(+1); break;
      case KEY_8: servoNudge(-1); break;
      case KEY_5: servoCenter(); break;
      case KEY_STAR: if (!e.repeat) musicPlayOrNext(); break;   // лише нове натискання
      case KEY_HASH: musicStop(); break;
    }
  }
}

// ---------- Задача: мотори ----------
// Прокидається щонайменше кожні 10 мс, щоб фільтр безпеки (safety.h) встигав
// загальмувати навіть тоді, коли нових команд немає.
void motorTask(void *) {
  Drive current = DRIVE_STOP, wanted = DRIVE_STOP;
  TickType_t wantedAt = 0;
  const TickType_t timeout = pdMS_TO_TICKS(MOVE_TIMEOUT_MS);
  for (;;) {
    Drive d;
    if (xQueueReceive(driveQueue, &d, pdMS_TO_TICKS(10)) == pdTRUE) {
      wanted = d;
      wantedAt = xTaskGetTickCount();
    } else if (xTaskGetTickCount() - wantedAt > timeout) {
      wanted = DRIVE_STOP;                    // тайм-аут: команди припинились
    }
    Drive out = safetyFilter(wanted);
    if (out != current) {                     // надсилаємо тільки при зміні
      motorsDrive(out);
      current = out;
      for (int i = 0; i < 4; i++) telemetry.motor[i] = out.m[i];
    }
  }
}

// ---------- Задача: плавний рух серво ----------
void servoTask(void *) {
  int angle = SERVO_CENTER;
  int target = -1;                            // -1 = немає цілі
  const TickType_t period = pdMS_TO_TICKS(1000 / SERVO_DEG_PER_SEC);
  const TickType_t timeout = pdMS_TO_TICKS(MOVE_TIMEOUT_MS);
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, period);
    if (xTaskGetTickCount() - servoLastCmd > timeout) servoDir = 0;
    if (servoCenterReq) { servoCenterReq = false; target = SERVO_CENTER; }
    if (servoGotoReq >= 0) { target = servoGotoReq; servoGotoReq = -1; servoDir = 0; }
    int step = servoDir;
    if (step != 0) target = -1;               // рух вгору/вниз скасовує центрування
    else if (target >= 0) step = (target > angle) - (target < angle);
    if (target == angle) target = -1;
    int next = constrain(angle + step, 0, 180);
    if (next != angle) { angle = next; servoWrite(angle); telemetry.servoAngle = angle; }
  }
}

void setup() {
#if DEBUG_SERIAL
  Serial.begin(115200);
#endif
  motorsBegin(PIN_MOTOR_RX, PIN_MOTOR_TX);
  musicBegin(PIN_BUZZER, BUZZER_DUTY);
  pcmBegin(PIN_BUZZER);
  speechBegin(SPEECH_VOLUME);
  synthBegin(SYNTH_GAIN);

  // перевірка серво: крайні положення, потім центр
  servoBegin(PIN_SERVO);
  servoWrite(180); delay(1000);
  servoWrite(0);   delay(1000);
  servoWrite(SERVO_CENTER);

  irQueue    = xQueueCreate(8, sizeof(IrEvent));
  driveQueue = xQueueCreate(1, sizeof(Drive));
  irBegin(PIN_IR, irQueue);

  xTaskCreatePinnedToCore(irTask,    "ir",    3072, nullptr, 3, nullptr, 1);
  xTaskCreatePinnedToCore(motorTask, "motor", 3072, nullptr, 2, nullptr, 1);
  xTaskCreatePinnedToCore(servoTask, "servo", 2048, nullptr, 2, nullptr, 1);

  sensorsBegin();
  gamepadBegin();
#if DEBUG_SERIAL
  Serial.print("Bluetooth MAC (запишіть у контролер PS3): ");
  Serial.println(gamepadAddress());
#endif
#if DEBUG_SERIAL
  Serial.printf("Пам'ять після Bluetooth: %u, найбільший блок %u\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
#endif
  webBegin();                // Wi-Fi + веб-сторінка (якщо ENABLE_WIFI; після Bluetooth)
  camLinkBegin();            // зв'язок з модулем камери (якщо ENABLE_CAM_LINK)
}

void loop() {
  vTaskDelete(nullptr);   // усе працює в задачах
}
