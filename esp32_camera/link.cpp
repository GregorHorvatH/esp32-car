#include "link.h"
#include "config.h"
#include "link_proto.h"
#include "car_ota.h"
#include "camera_ctl.h"

static constexpr size_t LINK_LINE_MAX = 1536;

static HardwareSerial &s_uart = Serial2;
static SemaphoreHandle_t s_lock = nullptr;    // доступ до збережених JSON
static SemaphoreHandle_t s_txLock = nullptr;  // щоб рядки різних задач не перемішувалися

static char s_fast[LINK_LINE_MAX];
static char s_slow[LINK_LINE_MAX];
static char s_tracks[768];                     // список мелодій машинки: {"tracks":[...]}
static size_t s_fastLen = 0, s_slowLen = 0, s_tracksLen = 0;
static volatile uint32_t s_lastRxMs = 0;
static volatile bool s_everRx = false;
static volatile uint32_t s_badLines = 0;

static void store(char *dst, size_t &dstLen, const char *src, size_t len) {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  memcpy(dst, src, len);
  dst[len] = 0;
  dstLen = len;
  xSemaphoreGive(s_lock);
}

static void handleLine(char *line, size_t len) {
  if (!linkCheck(line, len)) { s_badLines++; return; }    // пошкоджений рядок
  if (len >= 3 && line[0] == 'U' && line[1] == ' ') { carOtaOnReply(line); return; }   // відповіді оновлення
  if (!strcmp(line, "K light"))  { lightToggle(); return; }                             // кнопка R1 геймпада
  if (!strcmp(line, "K preset")) { cameraNextPreset(); return; }                        // кнопка △ геймпада
  if (len < 3 || line[1] != ' ' || line[2] != '{') return;   // очікуємо "F {..." або "S {..."
  if (line[0] == 'F')      store(s_fast, s_fastLen, line + 2, len - 2);
  else if (line[0] == 'S') store(s_slow, s_slowLen, line + 2, len - 2);
  else if (line[0] == 'T') { if (len - 2 < sizeof(s_tracks)) store(s_tracks, s_tracksLen, line + 2, len - 2); }
  else return;
  s_lastRxMs = millis();
  s_everRx = true;
}

static void linkTask(void *) {
  static char line[LINK_LINE_MAX];
  size_t len = 0;
  bool overflow = false;
  for (;;) {
    int c = s_uart.read();
    if (c < 0) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
    if (c == '\n') {
      if (!overflow) handleLine(line, len);
      len = 0;
      overflow = false;
    } else if (c != '\r') {
      if (len < LINK_LINE_MAX - 1) line[len++] = (char)c;
      else overflow = true;                     // задовгий рядок — відкидаємо цілком
    }
  }
}

void linkBegin() {
  s_lock = xSemaphoreCreateMutex();
  s_txLock = xSemaphoreCreateMutex();
  s_uart.setRxBufferSize(2048);
  s_uart.setRxFIFOFull(32);            // див. машинку: поріг 120 з 128 байтів — замало запасу
  s_uart.begin(LINK_BAUD, SERIAL_8N1, PIN_LINK_RX, PIN_LINK_TX);
  xTaskCreatePinnedToCore(linkTask, "link", 4096, nullptr, 3, nullptr, 1);
}

void linkSend(const char *line) {
  char buf[136];
  size_t len = strnlen(line, 128);
  memcpy(buf, line, len);
  len = linkSeal(buf, len, sizeof(buf));
  if (!len) return;
  xSemaphoreTake(s_txLock, portMAX_DELAY);
  s_uart.write((const uint8_t *)buf, len);
  xSemaphoreGive(s_txLock);
}

uint32_t linkBadLines() { return s_badLines; }

bool linkSendBuf(char *buf, size_t len, size_t cap) {
  len = linkSeal(buf, len, cap);
  if (!len) return false;
  xSemaphoreTake(s_txLock, portMAX_DELAY);
  s_uart.write((const uint8_t *)buf, len);
  xSemaphoreGive(s_txLock);
  return true;
}

void linkSetBaud(uint32_t baud) {
  xSemaphoreTake(s_txLock, portMAX_DELAY);
  s_uart.flush();
  s_uart.updateBaudRate(baud);
  xSemaphoreGive(s_txLock);
}

uint32_t linkAgeMs() {
  return s_everRx ? millis() - s_lastRxMs : UINT32_MAX;
}

bool linkOnline() {
  return linkAgeMs() < LINK_TIMEOUT_MS;
}

static size_t copyOut(const char *src, size_t srcLen, char *dst, size_t cap) {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  size_t n = srcLen < cap - 1 ? srcLen : 0;     // не влазить — краще нічого, ніж обрізаний JSON
  memcpy(dst, src, n);
  dst[n] = 0;
  xSemaphoreGive(s_lock);
  return n;
}

size_t linkCopyFast(char *dst, size_t cap) { return copyOut(s_fast, s_fastLen, dst, cap); }
size_t linkCopySlow(char *dst, size_t cap) { return copyOut(s_slow, s_slowLen, dst, cap); }
size_t linkCopyTracks(char *dst, size_t cap) { return copyOut(s_tracks, s_tracksLen, dst, cap); }
