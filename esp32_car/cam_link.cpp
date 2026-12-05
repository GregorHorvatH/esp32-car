#include "cam_link.h"
#include "config.h"
#include "remote.h"
#include "controls.h"
#include "music.h"
#include "link_proto.h"
#include <Update.h>
#include <mbedtls/base64.h>
#include <esp_rom_crc.h>

#if ENABLE_CAM_LINK
static HardwareSerial &camSerial = Serial1;
#ifndef CAM_LINK_DEBUG
#define CAM_LINK_DEBUG 0
#endif
static uint32_t s_txBytes = 0, s_rxBytes = 0, s_rxLines = 0, s_rxBad = 0;
// Запити від кнопок геймпада камері — надсилаються з задачі зв'язку ("K light", "K preset")
static volatile bool s_lightReq = false, s_presetReq = false;

void camLinkLightToggle() { s_lightReq = true; }
void camLinkNextPreset()  { s_presetReq = true; }
#if CAM_LINK_DEBUG
#define DBG(...) Serial.printf(__VA_ARGS__)
#else
#define DBG(...)
#endif

// Рядок даних прошивки: "U D <зсув> <base64 до 1024 байтів>" — ~1.4 КБ
static constexpr size_t LINE_CAP = 1600;

static void sendLine(const char *fmt, ...) {
  char buf[96];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof(buf) - 4, fmt, ap);
  va_end(ap);
  if (n <= 0) return;
  size_t len = linkSeal(buf, (size_t)n, sizeof(buf));
  if (len) s_txBytes += camSerial.write((const uint8_t *)buf, len);
}

static void sendJson(char kind, void (*fill)(JsonBuf &)) {
  static char buf[2048];
  JsonBuf j{buf, sizeof(buf)};
  j.add("%c {", kind);
  fill(j);
  j.add("}");
  if (j.len >= sizeof(buf) - 1) return;                     // обрізаний JSON — не шлемо
  size_t n = linkSeal(buf, j.len, sizeof(buf));
  if (n) s_txBytes += camSerial.write((const uint8_t *)buf, n);
}

// ======================= Оновлення прошивки через камеру =======================
// Камера (вона ініціює, машинка лише відповідає):
//   "U S <розмір> <md5>"  почати       -> "U R" готово | "U E <причина>"
//   "U B <бод>"           нова швидкість -> "U B" (ще на старій), потім обидві перемикаються
//   "U P"                 перевірка зв'язку -> "U P"
//   "U D <зсув> <довжина> <crc32> <base64>" шматок -> "U A <наступний зсув>" | "U N <очікуваний зсув>"
//   "U F"                 кінець        -> "U K" і перезавантаження | "U E <причина>"
//   "U X"                 скасувати
// Під час оновлення мотори заблоковані, метрики не надсилаються.
// Якщо 10 с немає жодного "U" — оновлення скасовується (стара прошивка лишається).

static bool s_updating = false;
static size_t s_size = 0, s_expected = 0;
static bool s_nakSent = false;
static uint32_t s_lastUpdMs = 0;
static uint32_t s_baudSwitchMs = 0;     // коли перейшли на швидкість оновлення (0 — на звичайній)
static uint8_t s_chunk[1024];
// Шматки збираються в блок 4 КБ і пишуться у флеш одним разом — коли камера вже надіслала
// весь блок і чекає підтвердження. Під час запису у флеш переривання UART затримуються,
// тож у цей момент по дроту нічого не має йти (інакше апаратний FIFO переповнюється).
static constexpr size_t BLOCK = 4096;
static uint8_t s_block[BLOCK];
static size_t s_blockLen = 0;

static void setBaud(uint32_t baud) {
  camSerial.flush();                    // дочекатися, поки піде відповідь на старій швидкості
  camSerial.updateBaudRate(baud);
}

static void updateStop() {
  if (Update.isRunning()) Update.abort();
  s_updating = false;
  if (s_baudSwitchMs) { setBaud(CAM_LINK_BAUD); s_baudSwitchMs = 0; }
  motorsLock(false);
}

static void handleUpdate(char *cmd) {
  s_lastUpdMs = millis();
  switch (cmd[2]) {
    case 'S': {
      unsigned long size = 0;
      char md5[33] = "";
      if (sscanf(cmd + 3, "%lu %32s", &size, md5) != 2 || strlen(md5) != 32) { sendLine("U E args"); return; }
      if (Update.isRunning()) Update.abort();
      motorsLock(true);
      if (!Update.begin(size)) { sendLine("U E begin %u", Update.getError()); updateStop(); return; }
      Update.setMD5(md5);
      s_updating = true; s_size = size; s_expected = 0; s_nakSent = false; s_blockLen = 0;
      sendLine("U R");
      break;
    }
    case 'B': {
      unsigned long baud = strtoul(cmd + 3, nullptr, 10);
      if (!s_updating || baud < 9600 || baud > 2000000) { sendLine("U E baud"); return; }
      sendLine("U B");
      setBaud(baud);
      s_baudSwitchMs = millis();
      break;
    }
    case 'P': sendLine("U P"); break;
    case 'D': {
      if (!s_updating) { sendLine("U E idle"); return; }
      char *p = cmd + 3;
      unsigned long off = strtoul(p, &p, 10);
      unsigned long want = strtoul(p, &p, 10);
      unsigned long crc = strtoul(p, &p, 16);
      while (*p == ' ') p++;
      if (off != s_expected) {                // загубився шматок — попросити з потрібного місця
        DBG("[upd] off %lu, expected %u\n", off, (unsigned)s_expected);
        if (!s_nakSent) { sendLine("U N %u", (unsigned)s_expected); s_nakSent = true; }
        return;
      }
      size_t n = 0;
      if (mbedtls_base64_decode(s_chunk, sizeof(s_chunk), &n, (const unsigned char *)p, strlen(p)) != 0 ||
          n == 0 || n != want || s_expected + n > s_size || esp_rom_crc32_le(0, s_chunk, n) != crc) {
        DBG("[upd] bad chunk at %lu: n %u want %lu\n", off, (unsigned)n, want);
        if (!s_nakSent) { sendLine("U N %u", (unsigned)s_expected); s_nakSent = true; }
        return;
      }
      if (s_blockLen + n > BLOCK) { sendLine("U E block"); updateStop(); return; }   // камера шле блоки по 4 КБ
      memcpy(s_block + s_blockLen, s_chunk, n);
      s_blockLen += n;
      s_expected += n;
      if (s_blockLen == BLOCK || s_expected == s_size) {
        uint32_t t0 = millis();
        if (Update.write(s_block, s_blockLen) != s_blockLen) { sendLine("U E write %u", Update.getError()); updateStop(); return; }
        if (millis() - t0 > 60) DBG("[upd] write at %lu took %lu ms\n", off, millis() - t0);
        s_blockLen = 0;
      }
      s_nakSent = false;
      sendLine("U A %u", (unsigned)s_expected);
      break;
    }
    case 'F': {
      if (!s_updating || s_expected != s_size) { sendLine("U E size"); updateStop(); return; }
      if (!Update.end(true)) { sendLine("U E md5 %u", Update.getError()); updateStop(); return; }
      sendLine("U K");
      camSerial.flush();
      delay(300);
      ESP.restart();
      break;
    }
    case 'X': updateStop(); break;
  }
}

// ======================= Задача зв'язку =======================

static void camLinkTask(void *) {
  static char line[LINE_CAP];
  size_t len = 0;
  bool overflow = false;
  TickType_t lastFast = 0, lastSlow = 0;
  for (;;) {
    while (camSerial.available()) {
      int c = camSerial.read();
      s_rxBytes++;
      if (c == '\n') {
        if (!overflow && len) {
          if (linkCheck(line, len)) {
            s_rxLines++;
            if (line[0] == 'U' && line[1] == ' ') handleUpdate(line);
            else if (!s_updating) remoteCommand(line);
          } else {
            s_rxBad++;                                      // пошкоджений рядок — ігноруємо
            DBG("[link] bad line, len %u: %.12s\n", (unsigned)len, line);
          }
        }
        if (overflow) DBG("[link] overflow\n");
        len = 0; overflow = false;
      } else if (c != '\r') {
        if (len < LINE_CAP - 1) line[len++] = (char)c;
        else overflow = true;
      }
    }
    uint32_t ms = millis();
    if (s_updating || s_baudSwitchMs) {
      // на новій швидкості нічого не прийшло — повернутися до звичайної (камера зробить те саме)
      if (s_baudSwitchMs && ms - s_lastUpdMs > 2000) { setBaud(CAM_LINK_BAUD); s_baudSwitchMs = 0; }
      if (ms - s_lastUpdMs > 10000) updateStop();
      vTaskDelay(1);
      continue;                                             // під час оновлення метрики не шлемо
    }
    if (s_lightReq)  { s_lightReq = false;  sendLine("K light"); }
    if (s_presetReq) { s_presetReq = false; sendLine("K preset"); }
    TickType_t now = xTaskGetTickCount();
    static TickType_t lastTracks = 0;          // плейлист для сторінки (камера запам'ятовує останній)
    if (!lastTracks || now - lastTracks >= pdMS_TO_TICKS(CAM_TRACKS_MS)) { lastTracks = now | 1; sendJson('T', musicTracksJson); }
    if (now - lastFast >= pdMS_TO_TICKS(CAM_FAST_MS)) { lastFast = now; sendJson('F', remoteFastJson); }
    if (now - lastSlow >= pdMS_TO_TICKS(CAM_SLOW_MS)) { lastSlow = now; sendJson('S', remoteSystemJson); }
#if CAM_LINK_DEBUG
    static TickType_t lastDbg = 0;
    if (now - lastDbg >= pdMS_TO_TICKS(2000)) {
      lastDbg = now;
      Serial.printf("[camlink] tx %lu B, rx %lu B, %lu cmds, %lu bad, heap %u\n", (unsigned long)s_txBytes,
                    (unsigned long)s_rxBytes, (unsigned long)s_rxLines, (unsigned long)s_rxBad, (unsigned)ESP.getFreeHeap());
    }
#endif
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void camLinkBegin() {
#if CAM_LINK_DEBUG && !DEBUG_SERIAL
  Serial.begin(115200);
#endif
  camSerial.setRxBufferSize(8192);     // запас на час запису у флеш під час оновлення
  // Переривання, коли в апаратному FIFO (128 Б) набралося 32 байти. За замовчуванням 120 —
  // лишається 8 байтів запасу, і на 921600 бод при зайнятому процесорі байти губляться.
  camSerial.setRxFIFOFull(32);
  camSerial.setTxBufferSize(2048);     // метрики йдуть у буфер, задача не чекає на UART
  camSerial.begin(CAM_LINK_BAUD, SERIAL_8N1, PIN_CAM_RX, PIN_CAM_TX);
  xTaskCreatePinnedToCore(camLinkTask, "camlink", 4096, nullptr, 2, nullptr, 1);
}
#else
void camLinkBegin() {}
void camLinkLightToggle() {}
void camLinkNextPreset() {}
#endif
