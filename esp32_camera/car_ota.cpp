#include "car_ota.h"
#include <MD5Builder.h>
#include <esp_ota_ops.h>
#include <mbedtls/base64.h>
#include <esp_rom_crc.h>
#include "config.h"
#include "link.h"

static constexpr size_t CAR_SLOT_MAX = 0x1E0000;   // слот прошивки машинки (схема Minimal SPIFFS)
static constexpr size_t CHUNK = 1024;               // байтів прошивки в одному рядку
// Блок = сектор флешу (4 КБ). Наступний блок — лише після підтвердження попереднього:
// поки машинка стирає/пише сектор, переривання UART у неї затримуються, і все, що прийшло б
// у цей час, загубилося б.
static constexpr size_t BLOCK = 4096;
static constexpr int    MAX_RETRIES = 15;

enum State : uint8_t { IDLE, RECV, START, SEND, VERIFY, DONE, FAIL };
static const char *STATE_NAMES[] = {"idle", "recv", "start", "send", "verify", "done", "error"};

static volatile State s_state = IDLE;
static volatile uint8_t s_pct = 0;
static volatile uint32_t s_baud = 0;
static char s_msg[40] = "";
static char s_md5[33] = "";
static size_t s_size = 0;
static uint32_t s_t0 = 0, s_secs = 0;
static const esp_partition_t *s_part = nullptr;
static uint32_t s_timeouts = 0, s_naks = 0, s_maxAckMs = 0;   // діагностика передачі

struct Reply { char t; uint32_t v; char msg[24]; };
static QueueHandle_t s_replies = nullptr;

bool carOtaBusy() { return s_state != IDLE && s_state != DONE && s_state != FAIL; }

void carOtaOnReply(const char *line) {
  if (!s_replies) return;
  Reply r = {};
  r.t = line[2];
  const char *p = line + 3;
  while (*p == ' ') p++;
  r.v = strtoul(p, nullptr, 10);
  strlcpy(r.msg, p, sizeof(r.msg));
  xQueueSend(s_replies, &r, 0);
}

size_t carOtaJson(char *buf, size_t cap) {
  int n = snprintf(buf, cap, "{\"st\":\"%s\",\"pct\":%u,\"msg\":\"%s\",\"size\":%u,\"baud\":%lu,\"secs\":%lu,"
                   "\"to\":%lu,\"nak\":%lu,\"ackMax\":%lu}",
                   STATE_NAMES[s_state], s_pct, s_msg, (unsigned)s_size, (unsigned long)s_baud,
                   (unsigned long)(carOtaBusy() ? (millis() - s_t0) / 1000 : s_secs),
                   (unsigned long)s_timeouts, (unsigned long)s_naks, (unsigned long)s_maxAckMs);
  return n > 0 && (size_t)n < cap ? n : 0;
}

static void fail(const char *msg) {
  strlcpy(s_msg, msg, sizeof(s_msg));
  s_state = FAIL;
}

// Чекати відповідь потрібного типу; "U E ..." від машинки — помилка
static bool waitReply(char t, uint32_t ms, Reply *out = nullptr) {
  Reply r;
  uint32_t end = millis() + ms;
  while ((int32_t)(end - millis()) > 0) {
    if (xQueueReceive(s_replies, &r, pdMS_TO_TICKS(50)) != pdTRUE) continue;
    if (r.t == 'E') { snprintf(s_msg, sizeof(s_msg), "машинка: %s", r.msg); return false; }
    if (r.t == t) { if (out) *out = r; return true; }
  }
  return false;
}

static void sendf(const char *fmt, ...) {
  char buf[80];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof(buf) - 4, fmt, ap);
  va_end(ap);
  if (n > 0) linkSendBuf(buf, n, sizeof(buf));
}

static bool ping() {
  for (int i = 0; i < 3; i++) {
    xQueueReset(s_replies);
    sendf("U P");
    if (waitReply('P', 400)) return true;
  }
  return false;
}

static constexpr size_t LINE_CAP = CHUNK * 4 / 3 + 40;

static void relayRun(uint8_t *raw, char *line) {
  xQueueReset(s_replies);
  s_state = START; s_pct = 0; s_msg[0] = 0; s_baud = LINK_BAUD;
  s_timeouts = s_naks = s_maxAckMs = 0;
  uint32_t blockSent = 0;

  // 1. почати (машинка зупиняє мотори і готує слот)
  bool ok = false;
  for (int i = 0; i < 3 && !ok; i++) {
    sendf("U S %u %s", (unsigned)s_size, s_md5);
    ok = waitReply('R', 3000);
    if (!ok && s_msg[0]) break;                   // машинка відповіла помилкою
  }
  if (!ok) { if (!s_msg[0]) strcpy(s_msg, "машинка не відповідає"); s_state = FAIL; return; }

  // 2. підняти швидкість; не вийшло — передаємо на звичайній
  sendf("U B %lu", (unsigned long)CAR_OTA_BAUD);
  if (waitReply('B', 1000)) {
    vTaskDelay(pdMS_TO_TICKS(20));
    linkSetBaud(CAR_OTA_BAUD);
    if (ping()) s_baud = CAR_OTA_BAUD;
    else {                                        // машинка сама повернеться через 2 с тиші
      vTaskDelay(pdMS_TO_TICKS(2500));
      linkSetBaud(LINK_BAUD);
      if (!ping()) { fail("зв'язок втрачено"); sendf("U X"); return; }
    }
  }

  // 3. шматки з вікном: до WINDOW байтів у дорозі, далі чекаємо підтвердження
  s_state = SEND;
  size_t acked = 0, next = 0;
  int retries = 0;
  while (acked < s_size) {
    if (next == acked && next < s_size) {         // усе попереднє підтверджене — наступний блок
      size_t blockEnd = min(s_size, (next / BLOCK + 1) * BLOCK);
      size_t base = next;
      if (esp_partition_read(s_part, base, raw, blockEnd - base) != ESP_OK) { fail("читання флешу"); goto abort; }
      while (next < blockEnd) {
        size_t n = min(CHUNK, blockEnd - next);
        const uint8_t *data = raw + (next - base);
        int hl = snprintf(line, LINE_CAP, "U D %u %u %08lx ", (unsigned)next, (unsigned)n,
                          (unsigned long)esp_rom_crc32_le(0, data, n));
        size_t olen = 0;
        mbedtls_base64_encode((unsigned char *)line + hl, LINE_CAP - hl - 4, &olen, data, n);
        linkSendBuf(line, hl + olen, LINE_CAP);
        next += n;
      }
      blockSent = millis();
    }
    Reply r;
    if (xQueueReceive(s_replies, &r, pdMS_TO_TICKS(500)) == pdTRUE) {
      if (r.t == 'A' && r.v > acked) {
        acked = r.v; retries = 0;
        if (acked == next) s_maxAckMs = max(s_maxAckMs, millis() - blockSent);
      }
      else if (r.t == 'N') {                      // машинка загубила шматок — блок наново з її місця
        if (r.v > acked) acked = r.v;
        vTaskDelay(pdMS_TO_TICKS(30));            // дати долетіти решті блоку, щоб не змішувати
        xQueueReset(s_replies);
        next = acked; retries++; s_naks++;
      }
      else if (r.t == 'E') { snprintf(s_msg, sizeof(s_msg), "машинка: %s", r.msg); s_state = FAIL; goto abort; }
    } else {
      next = acked;                               // тиша — повторити з останнього підтвердженого
      retries++; s_timeouts++;
    }
    if (retries > MAX_RETRIES) { fail("забагато повторів"); goto abort; }
    s_pct = acked * 100 / s_size;
  }

  // 4. машинка перевіряє MD5 і перезавантажується
  s_state = VERIFY;
  xQueueReset(s_replies);
  sendf("U F");
  if (!waitReply('K', 15000)) { if (!s_msg[0]) strcpy(s_msg, "немає підтвердження"); s_state = FAIL; goto abort; }
  linkSetBaud(LINK_BAUD);
  s_pct = 100;
  s_secs = (millis() - s_t0) / 1000;
  s_state = DONE;
  return;

abort:
  sendf("U X");
  vTaskDelay(pdMS_TO_TICKS(50));
  linkSetBaud(LINK_BAUD);
  s_secs = (millis() - s_t0) / 1000;
  return;
}

// Буфери беруться лише на час оновлення: камері без PSRAM кожен кілобайт потрібен для Wi-Fi
static void relayTask(void *) {
  uint8_t *raw = (uint8_t *)malloc(BLOCK);
  char *line = (char *)malloc(LINE_CAP);
  if (raw && line) relayRun(raw, line);
  else fail("немає пам'яті");
  free(raw);
  free(line);
  vTaskDelete(nullptr);
}

// ---------- HTTP: прийом файлу ----------

static esp_err_t sendStatus(httpd_req_t *req, const char *status) {
  char buf[200];
  carOtaJson(buf, sizeof(buf));
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t statusHandler(httpd_req_t *req) { return sendStatus(req, "200 OK"); }

static esp_err_t uploadFail(httpd_req_t *req, const char *msg) {
  fail(msg);
  return sendStatus(req, "400 Bad Request");
}

static constexpr size_t UP_BUF = 2048;
static esp_err_t uploadRecv(httpd_req_t *req, uint8_t *buf, size_t len);

static esp_err_t uploadHandler(httpd_req_t *req) {
  if (carOtaBusy()) return sendStatus(req, "409 Conflict");
  size_t len = req->content_len;
  s_t0 = millis();
  s_size = len;
  s_msg[0] = 0;
  if (len < 4096 || len > CAR_SLOT_MAX) return uploadFail(req, "неправильний розмір файлу");
  s_part = esp_ota_get_next_update_partition(nullptr);   // вільний слот прошивки камери
  if (!s_part || len > s_part->size) return uploadFail(req, "немає місця");

  s_state = RECV; s_pct = 0;
  uint8_t *buf = (uint8_t *)malloc(UP_BUF);
  if (!buf) return uploadFail(req, "немає пам'яті");
  esp_err_t res = uploadRecv(req, buf, len);
  free(buf);
  return res;
}

static esp_err_t uploadRecv(httpd_req_t *req, uint8_t *buf, size_t len) {
  MD5Builder md5;
  md5.begin();
  size_t got = 0, erased = 0;
  int timeouts = 0;
  while (got < len) {
    int r = httpd_req_recv(req, (char *)buf, min(UP_BUF, len - got));
    if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
    if (r <= 0) return uploadFail(req, "передачу перервано");
    if (got == 0 && buf[0] != 0xE9) return uploadFail(req, "це не прошивка ESP32");
    while (erased < got + r) {                    // стирати флеш посекторно, на ходу
      if (esp_partition_erase_range(s_part, erased, 4096) != ESP_OK) return uploadFail(req, "стирання флешу");
      erased += 4096;
    }
    if (esp_partition_write(s_part, got, buf, r) != ESP_OK) return uploadFail(req, "запис флешу");
    md5.add(buf, r);
    got += r;
    s_pct = got * 100 / len;
  }
  md5.calculate();
  strlcpy(s_md5, md5.toString().c_str(), sizeof(s_md5));

  if (xTaskCreatePinnedToCore(relayTask, "carota", 6144, nullptr, 3, nullptr, 1) != pdPASS)
    return uploadFail(req, "немає пам'яті");
  return sendStatus(req, "200 OK");
}

void carOtaBegin(httpd_handle_t server) {
  s_replies = xQueueCreate(16, sizeof(Reply));
  httpd_uri_t up = {};
  up.uri = "/car/update"; up.method = HTTP_POST; up.handler = uploadHandler;
  httpd_register_uri_handler(server, &up);
  httpd_uri_t st = {};
  st.uri = "/car/status"; st.method = HTTP_GET; st.handler = statusHandler;
  httpd_register_uri_handler(server, &st);
}
