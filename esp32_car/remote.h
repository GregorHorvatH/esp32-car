#pragma once
#include <Arduino.h>
#include <stdarg.h>

// Спільне для всіх віддалених каналів керування (веб-сторінка, модуль камери по UART):
// розбір текстових команд і метрики машинки у JSON.

// Команди (текстовий рядок):
//   "D y x r"  рух: y вперед/назад, x боком, r розворот (-255..255) — повторювати кожні ~50 мс
//   "S 1|-1"   серво вгору/вниз (повторювати, доки тримають)
//   "C"        серво в центр
//   "M"        музика: грати / наступний трек;  "M p" — попередній;  "M n" — трек n (з 0)
//   "B"        гудок (повторювати кожні ≤200 мс, доки тримають)
//   "X"        музика: стоп
//   "G w 0|1"  віртуальна стіна (стрічка на підлозі) вимк/увімк;  "G b 0|1" — гальмо перед перешкодою
void remoteCommand(const char *cmd);

// Буфер для складання JSON без String
struct JsonBuf {
  char *p; size_t cap; size_t len = 0;
  void add(const char *fmt, ...) {
    if (len >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(p + len, cap - len, fmt, ap);
    va_end(ap);
    if (n > 0) len = min(cap - 1, len + (size_t)n);
  }
};

// Дописують поля (без фігурних дужок, перше поле — без коми спереду):
//   швидкі:   "motor":[..],"servo":..,"music":{..},"line":[L,M,R],"us":мм,"safe":{..},"ir":{..}[,"ps3":{..}]
//   системні: "up":..,"heap":{..},"tasks":[..],"cpu":[..]
// remoteSystemJson рахує завантаження CPU від попереднього виклику — викликати з одного місця.
void remoteFastJson(JsonBuf &j);
void remoteSystemJson(JsonBuf &j);
