#pragma once
#include <Arduino.h>

// Плата моторів V2: окремий контролер, команди по UART 9600 бод.
// Нумерація моторів як у бібліотеці ACB_CAR_ARM (1..4), колеса mecanum.

enum Move : uint8_t {
  MOVE_STOP,
  MOVE_FORWARD, MOVE_BACKWARD,
  MOVE_LEFT, MOVE_RIGHT,                // зсув боком
  MOVE_ROTATE_CCW, MOVE_ROTATE_CW,      // розворот на місці
  MOVE_FWD_LEFT, MOVE_FWD_RIGHT,        // діагоналі
  MOVE_BACK_LEFT, MOVE_BACK_RIGHT,
};

// Швидкості чотирьох коліс, -255..255 (знак = напрямок)
struct Drive {
  int16_t m[4];
  bool isStop() const { return !m[0] && !m[1] && !m[2] && !m[3]; }
  bool operator==(const Drive &o) const {
    return m[0] == o.m[0] && m[1] == o.m[1] && m[2] == o.m[2] && m[3] == o.m[3];
  }
  bool operator!=(const Drive &o) const { return !(*this == o); }
};

constexpr Drive DRIVE_STOP = {{0, 0, 0, 0}};

// Фіксований рух (кнопки пульта) -> швидкості коліс
Drive moveToDrive(Move move, int speed);

// Плавний рух (стіки): y — вперед(+)/назад(-), x — боком вправо(+)/вліво(-),
// r — розворот за годинниковою(+)/проти(-). Кожне значення -255..255.
Drive mixDrive(int y, int x, int r);

void motorsBegin(uint8_t rxPin, uint8_t txPin);

// Надіслати швидкості коліс. Мотор, у якого нічого не змінилось, не отримує пакет.
void motorsDrive(const Drive &d);

// Один мотор (1..4), speed -255..255
void motorSet(uint8_t motor, int speed);
