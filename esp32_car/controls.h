#pragma once
#include "motors.h"

// Спільні команди для всіх джерел керування (ІЧ-пульт, геймпад, ...).
// Безпечні для виклику з будь-якої задачі.

// Рух: діє, доки команди надходять; через MOVE_TIMEOUT_MS без команд — стоп.
void driveCommand(const Drive &d);

// Блокування моторів (оновлення прошивки): поки true, будь-які команди руху = стоп
void motorsLock(bool locked);

// Серво: dir = +1 / -1, рух триває, доки команди надходять
void servoNudge(int dir);
void servoCenter();
void servoGoto(int angle);   // плавно поїхати на кут 0..180 (90 — центр)
