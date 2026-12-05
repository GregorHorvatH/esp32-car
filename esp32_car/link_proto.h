#pragma once
// Формат рядка між машинкою і камерою:  <дані>*HH\n
// HH — XOR усіх байтів даних (дві шістнадцяткові цифри). Рядок із неправильною сумою
// відкидається: перешкоди від моторів чи перезавантаження плати не перетворяться на команду.
// Цей файл однаковий у esp32_car і esp32_camera.
#include <stddef.h>
#include <stdint.h>

static inline uint8_t linkXor(const char *s, size_t n) {
  uint8_t x = 0;
  for (size_t i = 0; i < n; i++) x ^= (uint8_t)s[i];
  return x;
}

// Дописує "*HH\n" до buf[0..len); повертає нову довжину або 0, якщо не влазить
static inline size_t linkSeal(char *buf, size_t len, size_t cap) {
  static const char HEX_DIGITS[] = "0123456789ABCDEF";
  if (len + 4 > cap) return 0;
  uint8_t x = linkXor(buf, len);
  buf[len++] = '*';
  buf[len++] = HEX_DIGITS[x >> 4];
  buf[len++] = HEX_DIGITS[x & 15];
  buf[len++] = '\n';
  return len;
}

static inline int linkHexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Перевіряє рядок без '\n'; якщо сума правильна — обрізає "*HH" і повертає true
static inline bool linkCheck(char *line, size_t &len) {
  if (len < 4 || line[len - 3] != '*') return false;
  int hi = linkHexVal(line[len - 2]), lo = linkHexVal(line[len - 1]);
  if (hi < 0 || lo < 0) return false;
  size_t n = len - 3;
  if (linkXor(line, n) != (uint8_t)(hi << 4 | lo)) return false;
  line[n] = 0;
  len = n;
  return true;
}
