#include "motors.h"

// Апаратний UART2 замість SoftwareSerial: байти йдуть через FIFO, задача не блокується.
static HardwareSerial &motorSerial = Serial2;

// Останній надісланий пакет кожного мотора (dir, value); 0xFF = ще не надсилали
static uint8_t s_lastDir[4]   = {0xFF, 0xFF, 0xFF, 0xFF};
static uint8_t s_lastValue[4] = {0xFF, 0xFF, 0xFF, 0xFF};

void motorsBegin(uint8_t rxPin, uint8_t txPin) {
  motorSerial.begin(9600, SERIAL_8N1, rxPin, txPin);
  motorsDrive(DRIVE_STOP);
}

// Протокол: [мотор][напрямок 1/2][швидкість 0 або 40..100]['\r']['\n']
void motorSet(uint8_t motor, int speed) {
  if (motor < 1 || motor > 4) return;
  speed = constrain(speed, -255, 255);
  uint8_t dir;
  if (motor == 1 || motor == 2) dir = speed > 0 ? 1 : 2;
  else                          dir = speed > 0 ? 2 : 1;    // мотори 3, 4 стоять дзеркально
  uint8_t value = speed == 0 ? 0 : map(abs(speed), 0, 255, 40, 100);

  uint8_t i = motor - 1;
  if (dir == s_lastDir[i] && value == s_lastValue[i]) return;   // нічого не змінилось
  s_lastDir[i] = dir;
  s_lastValue[i] = value;

  const uint8_t packet[5] = {motor, dir, value, '\r', '\n'};
  motorSerial.write(packet, sizeof(packet));
}

void motorsDrive(const Drive &d) {
  for (uint8_t m = 0; m < 4; m++) motorSet(m + 1, d.m[m]);
}

// Знаки швидкості для моторів 1..4 у кожному русі
static const int8_t MOVE_TABLE[][4] = {
  /* STOP       */ { 0,  0,  0,  0},
  /* FORWARD    */ {+1, +1, +1, +1},
  /* BACKWARD   */ {-1, -1, -1, -1},
  /* LEFT       */ {-1, +1, +1, -1},
  /* RIGHT      */ {+1, -1, -1, +1},
  /* ROTATE_CCW */ {-1, -1, +1, +1},
  /* ROTATE_CW  */ {+1, +1, -1, -1},
  /* FWD_LEFT   */ { 0, +1, +1,  0},
  /* FWD_RIGHT  */ {+1,  0,  0, +1},
  /* BACK_LEFT  */ {-1,  0,  0, -1},
  /* BACK_RIGHT */ { 0, -1, -1,  0},
};

Drive moveToDrive(Move move, int speed) {
  if (move > MOVE_BACK_RIGHT) move = MOVE_STOP;
  Drive d;
  for (uint8_t m = 0; m < 4; m++) d.m[m] = MOVE_TABLE[move][m] * speed;
  return d;
}

// Змішування для mecanum (узгоджено з MOVE_TABLE):
//   вперед: + + + +    вправо боком: + - - +    за годинниковою: + + - -
Drive mixDrive(int y, int x, int r) {
  int m[4] = {y + x + r, y - x + r, y - x - r, y + x - r};
  int peak = 255;
  for (int v : m) peak = max(peak, abs(v));
  Drive d;
  for (uint8_t i = 0; i < 4; i++) d.m[i] = (int32_t)m[i] * 255 / peak;   // зберегти пропорції
  return d;
}
