#include "web.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <esp_http_server.h>
#include <esp_rom_sys.h>
#include "config.h"
#include "remote.h"

#if ENABLE_WIFI

static constexpr int    MAX_SOCKETS = 7;        // HTTP + WebSocket з'єднань одночасно
static constexpr size_t JSON_SIZE   = 4096;

static httpd_handle_t s_server = nullptr;
static bool s_fsOk = false;
static bool s_staMode = false;

// ======================= Wi-Fi =======================

// Статистика розривів з роутером (видно на сторінці)
static volatile uint16_t s_wifiDrops = 0;
static volatile uint8_t  s_wifiLastReason = 0;

static void onWifiEvent(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    s_wifiDrops++;
    s_wifiLastReason = info.wifi_sta_disconnected.reason;
#if DEBUG_SERIAL
    Serial.printf("[WiFi] %lu ms: disconnected, reason %u, rssi %d\n", (unsigned long)millis(),
                  info.wifi_sta_disconnected.reason, info.wifi_sta_disconnected.rssi);
#endif
  }
#if DEBUG_SERIAL
  else if (ev == ARDUINO_EVENT_WIFI_STA_CONNECTED) Serial.printf("[WiFi] %lu ms: connected\n", (unsigned long)millis());
  else if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP)    Serial.printf("[WiFi] %lu ms: got IP\n", (unsigned long)millis());
#endif
}

static void wifiBegin() {
  if (WIFI_STA_SSID[0]) {
    WiFi.onEvent(onWifiEvent);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(WIFI_HOSTNAME);
    if (WIFI_STA_IP[0]) {
      IPAddress gw(WIFI_STA_GATEWAY[0], WIFI_STA_GATEWAY[1], WIFI_STA_GATEWAY[2], WIFI_STA_GATEWAY[3]);
      WiFi.config(IPAddress(WIFI_STA_IP[0], WIFI_STA_IP[1], WIFI_STA_IP[2], WIFI_STA_IP[3]), gw,
                  IPAddress(WIFI_STA_SUBNET[0], WIFI_STA_SUBNET[1], WIFI_STA_SUBNET[2], WIFI_STA_SUBNET[3]),
                  gw);   // DNS — роутер
    }
    WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASS);
    for (int i = 0; i < 100 && WiFi.status() != WL_CONNECTED; i++) delay(100);
    if (WiFi.status() == WL_CONNECTED) {
#if !ENABLE_PS3
      WiFi.setSleep(false);   // без енергозбереження: команди керування без затримок
#endif                        // (з Bluetooth енергозбереження обов'язкове)
      s_staMode = true;
      s_wifiDrops = 0;                       // невдалі спроби під час старту не рахуємо
      if (MDNS.begin(WIFI_HOSTNAME)) MDNS.addService("http", "tcp", 80);
      return;
    }
    WiFi.disconnect(true);
  }
  WiFi.mode(WIFI_AP);
  WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS);
}

String webUrl() {
  return "http://" + (s_staMode ? WiFi.localIP() : WiFi.softAPIP()).toString();
}

// ======================= Файли сторінки =======================

static const char *contentType(const String &p) {
  if (p.endsWith(".html")) return "text/html; charset=utf-8";
  if (p.endsWith(".css"))  return "text/css";
  if (p.endsWith(".js"))   return "application/javascript";
  if (p.endsWith(".json")) return "application/json";
  if (p.endsWith(".svg"))  return "image/svg+xml";
  if (p.endsWith(".png"))  return "image/png";
  if (p.endsWith(".ico"))  return "image/x-icon";
  return "application/octet-stream";
}

static const char NO_FS_PAGE[] =
  "<!doctype html><meta charset=utf-8><title>esp32-car</title>"
  "<h3>Файли сторінки не завантажені</h3>"
  "<p>Залийте теку <code>data/</code> у LittleFS: <code>tools/upload_fs.sh</code></p>";

static esp_err_t fileHandler(httpd_req_t *req) {
#if DEBUG_SERIAL
  Serial.printf("HTTP GET %s\n", req->uri);
#endif
  String path = req->uri;
  int q = path.indexOf('?');
  if (q >= 0) path.remove(q);
  if (path.endsWith("/")) path += "index.html";
  if (path.indexOf("..") >= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, nullptr);

  File f;
  bool gz = false;
  if (s_fsOk) {
    if (LittleFS.exists(path + ".gz")) { f = LittleFS.open(path + ".gz", "r"); gz = true; }
    else if (LittleFS.exists(path))    { f = LittleFS.open(path, "r"); }
  }
  if (!f) {
    if (path == "/index.html") {
      httpd_resp_set_type(req, "text/html; charset=utf-8");
      return httpd_resp_send(req, NO_FS_PAGE, HTTPD_RESP_USE_STRLEN);
    }
    return httpd_resp_send_404(req);
  }

#if DEBUG_SERIAL
  Serial.printf("  file %s%s, %u B, heap %u\n", path.c_str(), gz ? ".gz" : "", (unsigned)f.size(),
                (unsigned)ESP.getFreeHeap());
#endif
  httpd_resp_set_type(req, contentType(path));
  if (gz) httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");

  char buf[1024];
  size_t n, sent = 0;
  while ((n = f.read((uint8_t *)buf, sizeof(buf))) > 0) {
    esp_err_t e = httpd_resp_send_chunk(req, buf, n);
    if (e != ESP_OK) {
#if DEBUG_SERIAL
      Serial.printf("  send failed after %u B: %s\n", (unsigned)sent, esp_err_to_name(e));
#endif
      f.close();
      return ESP_FAIL;
    }
    sent += n;
  }
  f.close();
  esp_err_t e = httpd_resp_send_chunk(req, nullptr, 0);
#if DEBUG_SERIAL
  Serial.printf("  sent %u B: %s\n", (unsigned)sent, esp_err_to_name(e));
#endif
  return e;
}

// ======================= WebSocket =======================

// Команди зі сторінки — текстові кадри, формат див. remote.h
static esp_err_t wsHandler(httpd_req_t *req) {
  if (req->method == HTTP_GET) {               // рукостискання — сторінка під'єдналася
#if DEBUG_SERIAL
    Serial.printf("WS connect fd=%d\n", httpd_req_to_sockfd(req));
#endif
    return ESP_OK;
  }

  httpd_ws_frame_t frame = {};
  esp_err_t r = httpd_ws_recv_frame(req, &frame, 0);
  if (r != ESP_OK || frame.len == 0) return r;
  uint8_t buf[128];
  if (frame.len >= sizeof(buf)) return ESP_FAIL;
  frame.payload = buf;
  r = httpd_ws_recv_frame(req, &frame, frame.len);
  if (r == ESP_OK && frame.type == HTTPD_WS_TYPE_TEXT) {
    buf[frame.len] = 0;
    remoteCommand((const char *)buf);
  }
  return r;
}

// Дескриптори сокетів усіх відкритих WebSocket-з'єднань
static size_t wsClients(int *fds) {
  size_t n = MAX_SOCKETS;
  int all[MAX_SOCKETS];
  if (!s_server || httpd_get_client_list(s_server, &n, all) != ESP_OK) return 0;
  size_t k = 0;
  for (size_t i = 0; i < n; i++)
    if (httpd_ws_get_fd_info(s_server, all[i]) == HTTPD_WS_CLIENT_WEBSOCKET) fds[k++] = all[i];
  return k;
}

static char s_json[JSON_SIZE];
static size_t s_jsonLen = 0;
static volatile bool s_sending = false;

// Виконується в задачі HTTP-сервера (httpd_queue_work) — без гонок із самим сервером
static void broadcastWork(void *) {
  int fds[MAX_SOCKETS];
  size_t n = wsClients(fds);
  httpd_ws_frame_t frame = {};
  frame.type = HTTPD_WS_TYPE_TEXT;
  frame.payload = (uint8_t *)s_json;
  frame.len = s_jsonLen;
  for (size_t i = 0; i < n; i++) httpd_ws_send_frame_async(s_server, fds[i], &frame);
  s_sending = false;
}

// ======================= Метрики =======================

static void buildMetrics(int viewers) {
  JsonBuf j{s_json, sizeof(s_json)};
  j.add("{");
  remoteSystemJson(j);
  j.add(",");
  remoteFastJson(j);
  if (s_staMode) j.add(",\"wifi\":{\"mode\":\"STA\",\"rssi\":%d,\"drops\":%u,\"reason\":%u}", WiFi.RSSI(),
                       (unsigned)s_wifiDrops, (unsigned)s_wifiLastReason);
  else           j.add(",\"wifi\":{\"mode\":\"AP\",\"sta\":%d}", WiFi.softAPgetStationNum());
  j.add(",\"ws\":%d}", viewers);
  s_jsonLen = j.len;
}

static void metricsTask(void *) {
  int fds[MAX_SOCKETS];
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(METRICS_PERIOD_MS));
#if DEBUG_SERIAL
    static uint32_t dbgTick = 0;
    if (++dbgTick % (2000 / METRICS_PERIOD_MS) == 0)
      esp_rom_printf("[MEM] free %u, min %u, block %u\n", (unsigned)ESP.getFreeHeap(),
                     (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
#endif
    if (s_sending) continue;                    // попередня розсилка ще триває
    size_t viewers = wsClients(fds);
    if (!viewers) continue;                     // ніхто не дивиться — нічого не рахуємо
    buildMetrics(viewers);
    s_sending = true;
    if (httpd_queue_work(s_server, broadcastWork, nullptr) != ESP_OK) s_sending = false;
  }
}

// ======================= Старт =======================

void webBegin() {
  wifiBegin();
  s_fsOk = LittleFS.begin(true);   // true: відформатувати, якщо розділ ще порожній

  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.core_id = 0;                  // ядро 1 лишаємо для керування машинкою
  cfg.stack_size = 6144;
  cfg.max_open_sockets = MAX_SOCKETS;
  cfg.lru_purge_enable = true;      // забагато з'єднань — закрити найстаріше
  cfg.send_wait_timeout = 2;        // повільний браузер не блокує сервер надовго
  cfg.uri_match_fn = httpd_uri_match_wildcard;
  esp_err_t err = httpd_start(&s_server, &cfg);
#if DEBUG_SERIAL
  Serial.printf("httpd_start -> %s, heap %u, max block %u\n", esp_err_to_name(err),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
#endif
  if (err != ESP_OK) { s_server = nullptr; return; }

  httpd_uri_t ws = {};
  ws.uri = "/ws";
  ws.method = HTTP_GET;
  ws.handler = wsHandler;
  ws.is_websocket = true;
  httpd_register_uri_handler(s_server, &ws);

  httpd_uri_t files = {};
  files.uri = "/*";
  files.method = HTTP_GET;
  files.handler = fileHandler;
  httpd_register_uri_handler(s_server, &files);

  xTaskCreatePinnedToCore(metricsTask, "metrics", 4096, nullptr, 1, nullptr, 1);

#if DEBUG_SERIAL
  Serial.printf("Wi-Fi %s, сторінка: %s, LittleFS: %s\n", s_staMode ? "роутер" : "точка доступу",
                webUrl().c_str(), s_fsOk ? "ok" : "помилка");
#endif
}

#else   // ENABLE_WIFI == 0: Wi-Fi вимкнено, сторінку роздає модуль камери
void webBegin() {}
String webUrl() { return String(); }
#endif
