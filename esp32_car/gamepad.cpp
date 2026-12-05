#include "gamepad.h"
#include "cam_link.h"
#include "config.h"

#if ENABLE_PS3
#include <Ps3Controller.h>
#include "controls.h"
#include "music.h"
#if DEBUG_SERIAL
#include <esp_gap_bt_api.h>
extern "C" bool ps3DebugPrint;   // діагностика всередині PS3-бібліотеки

// Події Bluetooth GAP: видно, чи контролер узагалі намагається під'єднатися
static void onGapEvent(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t *p) {
  switch (ev) {
    case ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT:
      Serial.printf("[GAP] ACL connect stat=%d " ESP_BD_ADDR_STR "\n",
                    p->acl_conn_cmpl_stat.stat, ESP_BD_ADDR_HEX(p->acl_conn_cmpl_stat.bda));
      break;
    case ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT:
      Serial.printf("[GAP] ACL disconnect reason=0x%02x\n", p->acl_disconn_cmpl_stat.reason);
      break;
    case ESP_BT_GAP_AUTH_CMPL_EVT:
      Serial.printf("[GAP] auth stat=%d\n", p->auth_cmpl.stat);
      break;
    default:
      Serial.printf("[GAP] event %d\n", ev);
  }
}
#endif

// Ядро esp32 4.x при старті звільняє пам'ять Bluetooth, якщо жодна «офіційна»
// BT-бібліотека не позначила, що вона використовується. PS3-бібліотека цього не робить:
// позначаємо Classic BT як потрібний, а BLE — ні, щоб його пам'ять звільнилася
// (без цього разом із Wi-Fi не вистачає оперативної пам'яті).
extern "C" bool btClassicInUse(void) { return true; }
extern "C" bool bleInUse(void) { return false; }

static constexpr int      STICK_DEADZONE = 16;   // з 128: ігноруємо дрейф стіка
static constexpr int      SERVO_STICK_TH = 64;    // наскільки відхилити правий стік для серво
static constexpr uint32_t POLL_MS        = 40;    // частота опитування стіків

// Стік -128..127 -> -255..255 з мертвою зоною
static int stickToSpeed(int v) {
  if (abs(v) < STICK_DEADZONE) return 0;
  return constrain(v * 2, -255, 255);
}

// Кнопки-події приходять із задачі Bluetooth (ядро 0)
static void onPs3Event() {
  if (Ps3.event.button_down.r3)       servoCenter();      // натиснути правий стік
  if (Ps3.event.button_down.r1)       camLinkLightToggle();
  if (Ps3.event.button_down.triangle) camLinkNextPreset();  // пресети камери по колу
  if (Ps3.event.button_down.square)   musicPrev();
  if (Ps3.event.button_down.circle)   musicPlayOrNext();
  if (Ps3.event.button_down.start)    musicPlayOrNext();
  if (Ps3.event.button_down.select)   musicStop();
}

static void onPs3Connect() {
  Ps3.setPlayer(1);            // засвітити індикатор 1 на контролері
}

static void gamepadTask(void *) {
  bool wasMoving = false;
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(POLL_MS));
    if (!Ps3.isConnected()) { wasMoving = false; continue; }

    const ps3_t &s = Ps3.data;
    int scale = s.button.l1 ? 2 : 1;           // L1 — повільний режим

    Drive d;
    if (s.button.up)         d = moveToDrive(MOVE_FORWARD,    CAR_SPEED / scale);
    else if (s.button.down)  d = moveToDrive(MOVE_BACKWARD,   CAR_SPEED / scale);
    else if (s.button.left)  d = moveToDrive(MOVE_ROTATE_CCW, CAR_SPEED / scale);
    else if (s.button.right) d = moveToDrive(MOVE_ROTATE_CW,  CAR_SPEED / scale);
    else {
      int y = -stickToSpeed(s.analog.stick.ly);   // стік угору = від'ємне значення
      int r =  stickToSpeed(s.analog.stick.lx);   // стік уліво / вправо — розворот
      // L2 / R2 — рух боком уліво / вправо; курки аналогові: сильніше тиснеш — швидше
      int x = stickToSpeed(((int)s.analog.button.r2 - (int)s.analog.button.l2) / 2);
      d = mixDrive(y / scale, x / scale, r / scale);
    }

    if (!d.isStop()) {
      driveCommand(d);
      wasMoving = true;
    } else if (wasMoving) {
      driveCommand(DRIVE_STOP);                   // відпустили стік — зупинитись одразу
      wasMoving = false;
    }

    if (s.button.cross) musicHorn();             // X — гудок, доки тримають

    int ry = s.analog.stick.ry;
    if (ry < -SERVO_STICK_TH)      servoNudge(+1);
    else if (ry > SERVO_STICK_TH)  servoNudge(-1);
  }
}

void gamepadBegin() {
  Ps3.attach(onPs3Event);
  Ps3.attachOnConnect(onPs3Connect);
#if DEBUG_SERIAL
  ps3DebugPrint = true;
#endif
  btStartMode(BT_MODE_CLASSIC_BT);   // контролер лише в режимі Classic (без BLE)
  bool ok = Ps3.begin();       // запускає Bluetooth (задачі стеку працюють на ядрі 0)
#if DEBUG_SERIAL
  esp_bt_gap_register_callback(onGapEvent);
  Serial.printf("Ps3.begin() -> %d\n", ok);
#else
  (void)ok;
#endif
  xTaskCreatePinnedToCore(gamepadTask, "gamepad", 4096, nullptr, 2, nullptr, 1);
}

GamepadState gamepadState() {
  GamepadState g{};
  g.connected = Ps3.isConnected();
  if (g.connected) {
    const ps3_t &s = Ps3.data;
    g.battery = s.status.battery;
    g.lx = s.analog.stick.lx;  g.ly = s.analog.stick.ly;
    g.rx = s.analog.stick.rx;  g.ry = s.analog.stick.ry;
  }
  return g;
}

String gamepadAddress() {
  return Ps3.getAddress();
}

#else  // ENABLE_PS3 == 0: Bluetooth не запускається, його пам'ять звільняє ядро

void gamepadBegin() {}
GamepadState gamepadState() { return GamepadState{}; }
String gamepadAddress() { return String(); }

#endif
