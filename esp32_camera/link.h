#pragma once
#include <Arduino.h>

// Зв'язок з машинкою по UART (рядок = повідомлення + контрольна сума, див. link_proto.h).
//
// Камера -> машинка: команди керування, ті самі, що приходять зі сторінки:
//   "D y x r"  рух (-255..255), "S 1|-1" серво, "C" серво в центр, "M[ p|n]" музика, "X" стоп музики, "B" гудок
//
// Машинка -> камера: метрики у JSON
//   "F {...}"  швидкі (мотори, серво, музика, ІЧ, PS3) — ~5 разів/с
//   "S {...}"  повільні (пам'ять, CPU, задачі FreeRTOS) — ~1 раз/с
//   "T {...}"  список мелодій — ~раз на 5 с
//   "K light" / "K preset"  кнопки геймпада: підсвітка, наступний пресет

void linkBegin();
void linkSend(const char *line);     // без '\n' — додається сам; безпечно з будь-якої задачі
// Довгий рядок: buf[0..len) без '\n', з запасом у 4 байти для контрольної суми
bool linkSendBuf(char *buf, size_t len, size_t cap);
void linkSetBaud(uint32_t baud);      // змінити швидкість UART (оновлення машинки)

bool linkOnline();                   // дані від машинки надходили протягом LINK_TIMEOUT_MS
uint32_t linkAgeMs();
uint32_t linkBadLines();               // скільки рядків відкинуто через неправильну контрольну суму                // скільки мс тому був останній рядок (UINT32_MAX — ще не було)

// Копіює останні JSON машинки в буфер; повертає довжину (0 — немає даних)
size_t linkCopyFast(char *dst, size_t cap);
size_t linkCopySlow(char *dst, size_t cap);
size_t linkCopyTracks(char *dst, size_t cap);   // {"tracks":[...]} — список мелодій
