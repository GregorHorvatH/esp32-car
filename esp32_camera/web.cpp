#include "web.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <LittleFS.h>
#include <esp_http_server.h>
#include <stdarg.h>
#include <esp_rom_sys.h>
#include <lwip/sockets.h>
#include "config.h"
#include "camera_ctl.h"
#include "link.h"
#include "car_ota.h"

static constexpr int    MAX_SOCKETS = 6;        // HTTP + WebSocket з'єднань на порту 80
static constexpr int    MAX_TASKS   = 32;
static constexpr size_t JSON_SIZE   = 5120;     // власні метрики + JSON машинки
static constexpr size_t CAR_JSON    = 1536;
static constexpr int    STREAM_MAX_CLIENTS = 1;   // відео — одному глядачу (два без PSRAM тягнуть погано);
                                                  // інший може забрати його собі: /stream?take=1

static httpd_handle_t s_server = nullptr;
static httpd_handle_t s_stream = nullptr;
static bool s_fsOk = false;
static bool s_staMode = false;
static volatile uint32_t s_sysWantAt = 0;      // коли сторінка востаннє просила таблицю задач ("Y")
static constexpr uint32_t SYS_WANT_MS = 2500;

// ======================= Wi-Fi =======================

static volatile uint16_t s_wifiDrops = 0;
static volatile uint8_t  s_wifiLastReason = 0;

static void onWifiEvent(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    s_wifiDrops++;
    s_wifiLastReason = info.wifi_sta_disconnected.reason;
  }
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
                  gw);
    }
    WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASS);
    for (int i = 0; i < 100 && WiFi.status() != WL_CONNECTED; i++) delay(100);
    if (WiFi.status() == WL_CONNECTED) {
      WiFi.setSleep(false);              // без енергозбереження: відео й керування без затримок
      s_staMode = true;
      s_wifiDrops = 0;
      if (MDNS.begin(WIFI_HOSTNAME)) MDNS.addService("http", "tcp", 80);
      return;
    }
    WiFi.disconnect(true);
  }
  WiFi.mode(WIFI_AP);
  WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS);
  WiFi.setSleep(false);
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
  "<p>Залийте теку <code>data/</code> у LittleFS: <code>tools/upload_fs.sh camera</code></p>"
  "<p>Відео: <a href=/stream>:81/stream</a></p>";

static esp_err_t fileHandler(httpd_req_t *req) {
  String path = req->uri;
  int q = path.indexOf('?');
  if (q >= 0) path.remove(q);
  if (path.endsWith("/")) path += "index.html";
  if (path.indexOf("..") >= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, nullptr);
  if (path == "/stream") {               // зручність: :80/stream -> :81/stream
    String loc = "http://" + (s_staMode ? WiFi.localIP() : WiFi.softAPIP()).toString() + ":81/stream";
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", loc.c_str());
    return httpd_resp_send(req, nullptr, 0);
  }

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

  httpd_resp_set_type(req, contentType(path));
  if (gz) httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");

  char buf[1024];
  size_t n;
  while ((n = f.read((uint8_t *)buf, sizeof(buf))) > 0) {
    if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) { f.close(); return ESP_FAIL; }
  }
  f.close();
  return httpd_resp_send_chunk(req, nullptr, 0);
}

// ======================= Відео (порт 81) =======================

#define PART_BOUNDARY "frame"
static const char STREAM_TYPE[] = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char STREAM_SEP[]  = "\r\n--" PART_BOUNDARY "\r\n";

static volatile int s_streamClients = 0;
static volatile bool s_streamPaused = false;     // під час прошивки по Wi-Fi відео вимкнене
static volatile uint32_t s_frameCount = 0;      // усього знятих кадрів (для fps)
static portMUX_TYPE s_streamMux = portMUX_INITIALIZER_UNLOCKED;

// Один знімач на всіх: задача capture бере кадр із сенсора й віддає той самий буфер усім глядачам
// одночасно; буфер повертається драйверу, коли кадр відправили всі (refs = 0). Раніше кожен глядач
// сам брав кадр з єдиного буфера сенсора — глядачі стояли в черзі один за одним і відео смикалось або
// ставало на секунди. Копій кадрів не робимо: без PSRAM пам'яті на них бракує, коли Wi-Fi завантажений.
static camera_fb_t *s_fb = nullptr;             // поточний кадр (під s_streamMux)
static int s_refs = 0, s_taken = 0;             // скільки його зараз надсилають; скільки глядачів узяли
static uint32_t s_seq = 0;                      // номер поточного кадру
static bool s_capRunning = false;
static volatile uint32_t s_capNull = 0, s_capWait = 0, s_capLen = 0;   // діагностика знімача
static volatile bool s_photo = false, s_capIdle = false;   // фото: знімач відео стоїть, сенсор у фото

static void frameRelease() {
  camera_fb_t *done = nullptr;
  portENTER_CRITICAL(&s_streamMux);
  if (--s_refs == 0) { done = s_fb; s_fb = nullptr; }
  portEXIT_CRITICAL(&s_streamMux);
  if (done) esp_camera_fb_return(done);
}

// Поточний кадр, якщо він новіший за seq (тоді seq оновлюється), інакше nullptr
static camera_fb_t *frameTake(uint32_t &seq) {
  camera_fb_t *f = nullptr;
  portENTER_CRITICAL(&s_streamMux);
  if (s_fb && s_seq != seq) { f = s_fb; s_refs++; s_taken++; seq = s_seq; }
  portEXIT_CRITICAL(&s_streamMux);
  return f;
}

static void captureTask(void *) {
  for (;;) {
    portENTER_CRITICAL(&s_streamMux);
    bool stop = s_streamClients <= 0 || s_streamPaused, busy = s_fb != nullptr;
    if (stop && !busy) s_capRunning = false;     // рішення й прапорець — разом, щоб новий глядач не загубився
    portEXIT_CRITICAL(&s_streamMux);
    if (stop && !busy) break;
    if (busy) { vTaskDelay(pdMS_TO_TICKS(2)); continue; }   // попередній кадр ще надсилають
    if (s_photo) { s_capIdle = true; vTaskDelay(pdMS_TO_TICKS(5)); continue; }   // знімають фото — чекаємо
    s_capIdle = false;
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { s_capNull++; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    s_capLen = fb->len;
    portENTER_CRITICAL(&s_streamMux);
    s_fb = fb; s_refs = 1; s_taken = 0; s_seq++;
    portEXIT_CRITICAL(&s_streamMux);
    s_frameCount++;
    // чекаємо, поки кадр розберуть усі глядачі (не довше 300 мс), і відпускаємо свою частку
    for (int t = 0; t < 150 && s_taken < s_streamClients && !s_streamPaused; t++) vTaskDelay(pdMS_TO_TICKS(2));
    if (s_taken < s_streamClients) s_capWait++;
    frameRelease();
  }
  vTaskDelete(nullptr);
}

// Кожен глядач — окрема задача: сервер не блокується, кілька вкладок дивляться одночасно
static volatile uint32_t s_streamGen = 0;   // хто забрав відео — збільшує; старий потік бачить і завершується
struct StreamArg { httpd_req_t *req; uint32_t gen; };
static void streamTask(void *arg) {
  StreamArg *sa = (StreamArg *)arg;
  httpd_req_t *req = sa->req;
  const uint32_t gen = sa->gen;
  free(sa);
  char hdr[96];
  uint32_t seq = 0;
  esp_err_t r = ESP_OK;
  while (r == ESP_OK && !s_streamPaused && gen == s_streamGen) {
    camera_fb_t *f = frameTake(seq);
    if (!f) { vTaskDelay(pdMS_TO_TICKS(2)); continue; }
    int hl = snprintf(hdr, sizeof(hdr), "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", (unsigned)f->len);
    r = httpd_resp_send_chunk(req, STREAM_SEP, sizeof(STREAM_SEP) - 1);
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, hdr, hl);
    for (size_t off = 0; r == ESP_OK && off < f->len; off += 2048)   // шматками: менше пікове навантаження на пам'ять мережі
      r = httpd_resp_send_chunk(req, (const char *)f->buf + off, min((size_t)2048, f->len - off));
    frameRelease();
  }
  if (r == ESP_OK) httpd_resp_send_chunk(req, nullptr, 0);   // відео забрали — закриваємо потік, сторінка одразу покаже «зайнято»
  httpd_req_async_handler_complete(req);
  portENTER_CRITICAL(&s_streamMux);
  s_streamClients--;
  portEXIT_CRITICAL(&s_streamMux);
  vTaskDelete(nullptr);
}

static esp_err_t streamHandler(httpd_req_t *req) {
  // ?take=1 — забрати відео в того, хто дивиться зараз (кнопка «Дивитися тут» на сторінці)
  char q[32] = "", v[4] = "";
  bool take = httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
              httpd_query_key_value(q, "take", v, sizeof(v)) == ESP_OK && v[0] == '1';
  if (take && !s_streamPaused && s_streamClients >= STREAM_MAX_CLIENTS) {
    s_streamGen++;                                   // старий потік завершиться після поточного шматка
    for (int t = 0; t < 100 && s_streamClients >= STREAM_MAX_CLIENTS; t++) vTaskDelay(pdMS_TO_TICKS(10));
  }
  portENTER_CRITICAL(&s_streamMux);
  bool full = s_streamPaused || (!take && s_streamClients >= STREAM_MAX_CLIENTS);
  bool startCap = false;
  uint32_t gen = s_streamGen;
  if (!full) { s_streamClients++; if (!s_capRunning) { s_capRunning = true; startCap = true; } }
  portEXIT_CRITICAL(&s_streamMux);
  if (full) {                                        // зайнято: сторінка покаже «дивиться інший глядач»
    httpd_resp_set_status(req, "409 Conflict");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_sendstr(req, s_streamPaused ? "paused" : "busy");
  }
  if (startCap && xTaskCreatePinnedToCore(captureTask, "capture", 3072, nullptr, 2, nullptr, 1) != pdPASS) {
    portENTER_CRITICAL(&s_streamMux);
    s_capRunning = false;
    portEXIT_CRITICAL(&s_streamMux);
  }

  httpd_resp_set_type(req, STREAM_TYPE);
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");

  httpd_req_t *copy = nullptr;
  StreamArg *sa = nullptr;
  if (httpd_req_async_handler_begin(req, &copy) == ESP_OK && (sa = (StreamArg *)malloc(sizeof(StreamArg)))) {
    *sa = { copy, gen };
    if (xTaskCreatePinnedToCore(streamTask, "stream", 3072, sa, 2, nullptr, 1) == pdPASS) return ESP_OK;
    free(sa);
  }

  if (copy) httpd_req_async_handler_complete(copy);
  portENTER_CRITICAL(&s_streamMux);
  s_streamClients--;
  portEXIT_CRITICAL(&s_streamMux);
  return ESP_FAIL;
}

// Один кадр JPEG: http://<адреса>:81/capture. Поки йде відео — кадр знімача
// (сенсор у цей час зайнятий ним), інакше — новий знімок
static esp_err_t captureHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  if (s_capRunning) {                          // йде відео: беремо кадр знімача (до 1 с)
    uint32_t seq = 0;
    for (int t = 0; t < 500; t++) {
      if (camera_fb_t *f = frameTake(seq)) {
        esp_err_t r = httpd_resp_send(req, (const char *)f->buf, f->len);
        frameRelease();
        return r;
      }
      vTaskDelay(pdMS_TO_TICKS(2));
    }
    return httpd_resp_send_500(req);
  }
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) return httpd_resp_send_500(req);
  esp_err_t r = httpd_resp_send(req, (const char *)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return r;
}

// Фото у великій роздільності: http://<адреса>:81/photo?fs=14&q=12  (fs — framesize_t, 14 = 1280x1024)
// Буфер кадру тут той самий, що й для відео (~30 КБ, див. config.h): сенсор на мить перемикається
// у велику роздільність, а стиснений JPEG має вміститися в буфер. Не вмістився (драйвер такий кадр
// пропускає) — стискаємо до 50, а далі знімаємо меншу роздільність (у світлій деталізованій сцені
// 1280x1024 не влазить ні за якого стиснення). Відео на цей час стоїть (~0,5 с; з відступами — до ~10 с).
// Межа — 1280x1024: на 1600x1200 і більше сенсор не віддає кадрів навіть зі стисненням 40–50
// (тобто справа не в буфері). Більший буфер на час фото теж не виходить: вільно ~92 КБ, але
// одним шматком лише ~51 КБ, а драйверу під VGA треба 61 КБ суцільно.
// Відповідь: JPEG + заголовок X-Photo "ширина висота якість мс" або 503 з поясненням.
static esp_err_t photoHandler(httpd_req_t *req) {
  static volatile bool busy = false;
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Access-Control-Expose-Headers", "X-Photo");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  if (busy || s_streamPaused) { httpd_resp_set_status(req, "503 Service Unavailable"); return httpd_resp_sendstr(req, "busy"); }
  busy = true;
  char q[40] = "", v[8] = "";
  int fs = FRAMESIZE_SXGA, qual = -1;
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
    if (httpd_query_key_value(q, "fs", v, sizeof(v)) == ESP_OK) fs = atoi(v);
    if (httpd_query_key_value(q, "q", v, sizeof(v)) == ESP_OK) qual = atoi(v);
  }
  fs = constrain(fs, (int)FRAMESIZE_VGA, (int)FRAMESIZE_SXGA);
  // 1280x1024 при якості 12 — 30–31 КБ, впритул до буфера (30 КБ): кадр, що не влазить, драйвер чекає 4 с.
  // Навіть 15 у світлій кімнаті дає 29–30 КБ. Тому для нього за замовчуванням 20 (запас), для менших — 12.
  if (qual < 0) qual = fs >= FRAMESIZE_SXGA ? 20 : 12;
  qual = constrain(qual, 4, 50);

  // зупиняємо знімач відео (він дочекається, поки поточний кадр розберуть)
  s_capIdle = false; s_photo = true;
  for (int t = 0; t < 300 && s_capRunning && !s_capIdle; t++) vTaskDelay(pdMS_TO_TICKS(5));

  uint32_t t0 = millis();
  sensor_t *sn = esp_camera_sensor_get();
  const framesize_t oldFs = sn->status.framesize;
  const int oldQ = sn->status.quality;
  sn->set_quality(sn, qual);
  sn->set_framesize(sn, (framesize_t)fs);
  // Кадр, що не влазить у буфер, драйвер пропускає, і esp_camera_fb_get() повертає nullptr через 4 с.
  // Стиснення зменшує кадр мало (1280x720: якість 20 — 27 КБ, 50 — 22 КБ), тому драбина коротка:
  // не вліз — одразу стиснення 50; знову ні — менша роздільність. Ти отримуєш найбільше, що влазить.
  static const framesize_t LADDER[] = { FRAMESIZE_SXGA, FRAMESIZE_HD, FRAMESIZE_XGA, FRAMESIZE_SVGA, FRAMESIZE_VGA };
  camera_fb_t *fb = nullptr;
  int skip = 2;                                   // після зміни роздільності: кадр зі старого режиму й перехідний
  for (int i = 0; i < 10; i++) {
    camera_fb_t *f = esp_camera_fb_get();
    bool whole = f && f->len > 2 && f->buf[0] == 0xFF && f->buf[1] == 0xD8 &&
                 f->buf[f->len - 2] == 0xFF && f->buf[f->len - 1] == 0xD9;
    if (whole && skip == 0) { fb = f; break; }
    if (f) esp_camera_fb_return(f);
    if (whole) { skip--; continue; }
    // не вліз (або битий кадр)
    if (qual < 50) { qual = 50; sn->set_quality(sn, qual); skip = 1; continue; }
    int k = 0;
    while (k < 4 && LADDER[k] >= fs) k++;         // наступна менша роздільність
    if (fs <= FRAMESIZE_VGA || k >= 5) break;
    fs = LADDER[k]; qual = 20;
    sn->set_quality(sn, qual);
    sn->set_framesize(sn, (framesize_t)fs);
    skip = 2;
  }
  uint32_t ms = millis() - t0;

  esp_err_t r;
  if (fb) {
    char info[48];
    snprintf(info, sizeof(info), "%u %u %d %u", (unsigned)resolution[fs].width, (unsigned)resolution[fs].height, qual, (unsigned)ms);
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "X-Photo", info);
    r = httpd_resp_send(req, (const char *)fb->buf, fb->len);
    esp_camera_fb_return(fb);
  } else {
    httpd_resp_set_status(req, "503 Service Unavailable");
    r = httpd_resp_sendstr(req, "too big");
  }

  // назад у режим відео
  sn->set_framesize(sn, oldFs);
  sn->set_quality(sn, oldQ);
  if (camera_fb_t *d = esp_camera_fb_get()) esp_camera_fb_return(d);   // останній великий кадр — геть
  s_photo = false;
  busy = false;
  return r;
}

// ======================= WebSocket =======================

static void handleCommand(char *cmd) {
  switch (cmd[0]) {
    case 'D': case 'S': case 'C': case 'M': case 'X': case 'B': case 'G': case 'T':
      linkSend(cmd);                       // керування машинкою — по дроту
      break;
    case 'Y': s_sysWantAt = millis(); break;   // сторінка показує картку «Система»
    case 'L': lightSet((uint8_t)constrain(atoi(cmd + 1), 0, 255)); break;
    case 'R': cameraSetFrameSize((framesize_t)atoi(cmd + 1)); break;
    case 'V': cameraToggleVFlip(); break;
    case 'Q': cameraApplyPreset(atoi(cmd + 1)); break;   // "Q n" — пресет зображення
    case 'H': cameraToggleHMirror(); break;
    case 'P': {                            // "P назва значення" — налаштування зображення
      char name[16]; int v = 0;
      if (sscanf(cmd + 1, "%15s %d", name, &v) >= 1) cameraSetParam(name, v);
      break;
    }
  }
}

static esp_err_t wsHandler(httpd_req_t *req) {
  if (req->method == HTTP_GET) return ESP_OK;
  httpd_ws_frame_t frame = {};
  esp_err_t r = httpd_ws_recv_frame(req, &frame, 0);
  if (r != ESP_OK || frame.len == 0) return r;
  uint8_t buf[128];
  if (frame.len >= sizeof(buf)) return ESP_FAIL;
  frame.payload = buf;
  r = httpd_ws_recv_frame(req, &frame, frame.len);
  if (r == ESP_OK && frame.type == HTTPD_WS_TYPE_TEXT) {
    buf[frame.len] = 0;
    handleCommand((char *)buf);
  }
  return r;
}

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

// Клієнт, який перестав читати (прихована вкладка, телефон заснув), не повинен гальмувати решту:
// раніше кожна розсилка чекала на нього до send_wait_timeout, сервер не встигав приймати команди,
// а непрочитані дані з'їдали пам'ять — відео й керування завмирали для всіх.
// Тепер такому клієнту метрики пропускаються, а якщо він мовчить WS_STALL_MS — з'єднання закривається
// (сторінка сама перепідключиться, коли знову стане активною).
static constexpr uint32_t WS_STALL_MS = 4000;
static int      s_lagFd[MAX_SOCKETS];
static uint32_t s_lagSince[MAX_SOCKETS];   // 0 — встигає; інакше коли почав відставати
static size_t   s_lagN = 0;
static volatile uint32_t s_wsSkipped = 0, s_wsDropped = 0;

static bool canWrite(int fd) {
  fd_set w;
  FD_ZERO(&w);
  FD_SET(fd, &w);
  timeval tv = {0, 0};
  return select(fd + 1, nullptr, &w, nullptr, &tv) > 0;   // у буфері відправки є щонайменше половина місця
}

static void broadcastWork(void *) {
  int fds[MAX_SOCKETS];
  size_t n = wsClients(fds);
  httpd_ws_frame_t frame = {};
  frame.type = HTTPD_WS_TYPE_TEXT;
  frame.payload = (uint8_t *)s_json;
  frame.len = s_jsonLen;
  uint32_t now = millis() | 1;
  int lagFd[MAX_SOCKETS];
  uint32_t lagSince[MAX_SOCKETS];
  size_t lagN = 0;
  for (size_t i = 0; i < n; i++) {
    int fd = fds[i];
    uint32_t since = 0;
    for (size_t k = 0; k < s_lagN; k++) if (s_lagFd[k] == fd) since = s_lagSince[k];
    if (canWrite(fd)) {
      since = 0;
      if (httpd_ws_send_frame_async(s_server, fd, &frame) != ESP_OK) {
        httpd_sess_trigger_close(s_server, fd);
        s_wsDropped++;
        continue;
      }
    } else {
      s_wsSkipped++;
      if (!since) since = now;
      else if (now - since > WS_STALL_MS) {
        httpd_sess_trigger_close(s_server, fd);
        s_wsDropped++;
        continue;
      }
    }
    lagFd[lagN] = fd;
    lagSince[lagN++] = since;
  }
  memcpy(s_lagFd, lagFd, sizeof(int) * lagN);
  memcpy(s_lagSince, lagSince, sizeof(uint32_t) * lagN);
  s_lagN = lagN;
  s_sending = false;
}

// ======================= Метрики =======================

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

static TaskStatus_t s_tasks[MAX_TASKS];
static struct { TaskHandle_t h; configRUN_TIME_COUNTER_TYPE rt; } s_prev[MAX_TASKS];
static int s_prevN = 0;
static configRUN_TIME_COUNTER_TYPE s_prevTotal = 0;

static void addTasks(JsonBuf &j, bool list) {
  configRUN_TIME_COUNTER_TYPE total = 0;
  UBaseType_t n = uxTaskGetSystemState(s_tasks, MAX_TASKS, &total);
  configRUN_TIME_COUNTER_TYPE dTotal = total - s_prevTotal;

  auto pct = [&](const TaskStatus_t &t) -> int {
    for (int i = 0; i < s_prevN; i++)
      if (s_prev[i].h == t.xHandle && dTotal)
        return (int)((uint64_t)(t.ulRunTimeCounter - s_prev[i].rt) * 1000 / dTotal);
    return 0;
  };

  TaskHandle_t idle0 = xTaskGetIdleTaskHandleForCore(0);
  TaskHandle_t idle1 = xTaskGetIdleTaskHandleForCore(1);
  int cpu[2] = {0, 0};
  if (list) j.add(",\"tasks\":[");
  for (UBaseType_t i = 0; i < n; i++) {
    const TaskStatus_t &t = s_tasks[i];
    int p = pct(t);
    if (t.xHandle == idle0) cpu[0] = 1000 - p;
    if (t.xHandle == idle1) cpu[1] = 1000 - p;
#if CONFIG_FREERTOS_VTASKLIST_INCLUDE_COREID
    int core = t.xCoreID == tskNO_AFFINITY ? -1 : (int)t.xCoreID;
#else
    int core = -1;
#endif
    if (list) j.add("%s[\"%s\",%d,%u,%u,%d]", i ? "," : "", t.pcTaskName, core,
                    (unsigned)t.uxCurrentPriority, (unsigned)t.usStackHighWaterMark, p);
  }
  if (list) j.add("]");
  j.add(",\"cpu\":[%d,%d]", max(cpu[0], 0), max(cpu[1], 0));

  s_prevN = min((int)n, MAX_TASKS);
  for (int i = 0; i < s_prevN; i++) { s_prev[i].h = s_tasks[i].xHandle; s_prev[i].rt = s_tasks[i].ulRunTimeCounter; }
  s_prevTotal = total;
}

// fps рахуємо раз на секунду з лічильника кадрів
static uint32_t s_fpsX10 = 0, s_fpsLastMs = 0, s_fpsLastCount = 0;

static void updateFps(uint32_t now) {
  if (now - s_fpsLastMs < 1000) return;
  uint32_t c = s_frameCount;
  s_fpsX10 = (c - s_fpsLastCount) * 10000 / (now - s_fpsLastMs);
  s_fpsLastCount = c;
  s_fpsLastMs = now;
}

static char s_carBuf[CAR_JSON];

// Таблиці задач — найбільша частина метрик, а дивляться їх рідко. Тож: системне машинки ("car.s") —
// раз на секунду, таблиця задач камери — раз на секунду і лише поки сторінка просить ("Y" кожну
// секунду, коли картка «Система» на екрані). Менше трафіку Wi-Fi — більше лишається відео.

static void buildMetrics(int viewers) {
  JsonBuf j{s_json, sizeof(s_json)};
  uint32_t now = millis();
  updateFps(now);
  static uint8_t tick = 0;
  bool sysTick = ++tick % (1000 / METRICS_PERIOD_MS) == 0;
  bool camTasks = sysTick && s_sysWantAt && now - s_sysWantAt < SYS_WANT_MS;

  // --- камера ---
  j.add("{\"cam\":{\"up\":%lu", (unsigned long)now);
  j.add(",\"rst\":%d", (int)esp_reset_reason());   // чому перезапускалась (esp_reset_reason_t)
  j.add(",\"heap\":{\"free\":%u,\"min\":%u,\"blk\":%u}", (unsigned)ESP.getFreeHeap(),
        (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
  if (s_staMode) j.add(",\"wifi\":{\"mode\":\"STA\",\"rssi\":%d,\"drops\":%u,\"reason\":%u}", WiFi.RSSI(),
                       (unsigned)s_wifiDrops, (unsigned)s_wifiLastReason);
  else           j.add(",\"wifi\":{\"mode\":\"AP\",\"sta\":%d}", WiFi.softAPgetStationNum());
  j.add(",\"ws\":%d,\"wsSkip\":%lu,\"wsDrop\":%lu", viewers, (unsigned long)s_wsSkipped, (unsigned long)s_wsDropped);
  framesize_t fs = cameraFrameSize();
  j.add(",\"video\":{\"clients\":%d,\"fps\":%lu.%lu,\"fs\":%d,\"res\":\"%s\",\"max\":%d,"
        "\"light\":%u,\"vflip\":%d,\"hmirror\":%d,\"cap\":[%lu,%lu,%lu,%lu]}",
        s_streamClients, (unsigned long)(s_fpsX10 / 10), (unsigned long)(s_fpsX10 % 10), (int)fs,
        cameraFrameSizeName(fs), (int)CAMERA_MAX_FRAMESIZE, lightLevel(), cameraVFlip(), cameraHMirror(),
        (unsigned long)s_frameCount, (unsigned long)s_capNull, (unsigned long)s_capWait, (unsigned long)s_capLen);
  static char img[200];
  if (cameraParamsJson(img, sizeof(img))) j.add(",\"img\":%s", img);
  j.add(",\"preset\":%d", cameraPreset());
  addTasks(j, camTasks);
  j.add("}");

  static char ota[200];
  if (carOtaJson(ota, sizeof(ota))) j.add(",\"carota\":%s", ota);

  // --- зв'язок і машинка ---
  uint32_t age = linkAgeMs();
  j.add(",\"link\":{\"ok\":%d,\"age\":%ld,\"bad\":%lu}", linkOnline(), age == UINT32_MAX ? -1L : (long)age,
        (unsigned long)linkBadLines());
  if (linkOnline()) {
    j.add(",\"car\":{\"f\":");
    j.add("%s", linkCopyFast(s_carBuf, sizeof(s_carBuf)) ? s_carBuf : "null");
    if (sysTick) {
      j.add(",\"s\":");
      j.add("%s", linkCopySlow(s_carBuf, sizeof(s_carBuf)) ? s_carBuf : "null");
    }
    j.add("}");
  } else {
    j.add(",\"car\":null");
  }
  j.add("}");
  s_jsonLen = j.len;
}

static void metricsTask(void *) {
  int fds[MAX_SOCKETS];
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(METRICS_PERIOD_MS));
    ArduinoOTA.handle();                   // прошивка по Wi-Fi (під час прийому блокує — метрики й так не потрібні)
#if DEBUG_SERIAL
    static uint32_t dbgTick = 0;
    if (++dbgTick % (2000 / METRICS_PERIOD_MS) == 0)
      esp_rom_printf("[MEM] free %u, min %u, block %u, video %d\n", (unsigned)ESP.getFreeHeap(),
                     (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), s_streamClients);
#endif
    if (s_sending || !s_server) continue;
    size_t viewers = wsClients(fds);
    if (!viewers) continue;
    buildMetrics(viewers);
    s_sending = true;
    if (httpd_queue_work(s_server, broadcastWork, nullptr) != ESP_OK) s_sending = false;
  }
}

// ======================= Прошивка по Wi-Fi =======================

static void otaBegin() {
  ArduinoOTA.setHostname(WIFI_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.setMdnsEnabled(false);       // mDNS вже запущений у wifiBegin
  ArduinoOTA.onStart([]() {
    lightSet(0);
    // звільнити мережу і пам'ять під прошивку: глядачі відео відключаються самі
    s_streamPaused = true;
    for (int i = 0; i < 40 && s_streamClients > 0; i++) delay(50);
  });
  ArduinoOTA.onError([](ota_error_t e) {
    esp_rom_printf("[OTA] error %d\n", (int)e);
    s_streamPaused = false;                // не вдалося — відео знову доступне
  });
  ArduinoOTA.begin();                     // handle() викликає metricsTask — окрема задача зайва
}

// Список мелодій машинки для плеєра: {"tracks":[...]} або {} — машинка ще не надіслала
static esp_err_t tracksHandler(httpd_req_t *req) {
  char *buf = (char *)malloc(800);
  if (!buf) return httpd_resp_send_500(req);
  size_t n = linkCopyTracks(buf, 800);
  if (!n) { strcpy(buf, "{}"); n = 2; }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  esp_err_t r = httpd_resp_send(req, buf, n);
  free(buf);
  return r;
}

// ======================= Старт =======================

void webBegin() {
  wifiBegin();
  s_fsOk = LittleFS.begin(true);
  otaBegin();

  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.core_id = 0;
  cfg.stack_size = 6144;
  cfg.max_open_sockets = MAX_SOCKETS;
  cfg.lru_purge_enable = true;
  cfg.send_wait_timeout = 2;
  cfg.uri_match_fn = httpd_uri_match_wildcard;
  esp_err_t err = httpd_start(&s_server, &cfg);
#if DEBUG_SERIAL
  Serial.printf("httpd :80 -> %s, heap %u\n", esp_err_to_name(err), (unsigned)ESP.getFreeHeap());
#endif
  if (err == ESP_OK) {
    httpd_uri_t ws = {};
    ws.uri = "/ws"; ws.method = HTTP_GET; ws.handler = wsHandler; ws.is_websocket = true;
    httpd_register_uri_handler(s_server, &ws);
    carOtaBegin(s_server);                 // до "/*", інакше той перехопить GET /car/status
    httpd_uri_t tracks = {};
    tracks.uri = "/car/tracks"; tracks.method = HTTP_GET; tracks.handler = tracksHandler;
    httpd_register_uri_handler(s_server, &tracks);
    httpd_uri_t files = {};
    files.uri = "/*"; files.method = HTTP_GET; files.handler = fileHandler;
    httpd_register_uri_handler(s_server, &files);
  } else {
    s_server = nullptr;
  }
  xTaskCreatePinnedToCore(metricsTask, "metrics", 4096, nullptr, 1, nullptr, 1);   // і OTA теж

  // Окремий сервер для відео, щоб довгі потоки не займали сокети сторінки
  httpd_config_t sc = HTTPD_DEFAULT_CONFIG();
  sc.server_port = 81;
  sc.ctrl_port = 32769;                   // інший, ніж у першого сервера
  sc.core_id = 1;
  sc.stack_size = 3072;
  sc.max_open_sockets = STREAM_MAX_CLIENTS + 3;   // + місце для запитів «забрати відео» й /capture
  sc.lru_purge_enable = true;
  sc.send_wait_timeout = 3;
  err = httpd_start(&s_stream, &sc);
#if DEBUG_SERIAL
  Serial.printf("httpd :81 -> %s, heap %u\n", esp_err_to_name(err), (unsigned)ESP.getFreeHeap());
#endif
  if (err == ESP_OK) {
    httpd_uri_t st = {};
    st.uri = "/stream"; st.method = HTTP_GET; st.handler = streamHandler;
    httpd_register_uri_handler(s_stream, &st);
    httpd_uri_t cap = {};
    cap.uri = "/capture"; cap.method = HTTP_GET; cap.handler = captureHandler;
    httpd_register_uri_handler(s_stream, &cap);
    httpd_uri_t ph = {};
    ph.uri = "/photo"; ph.method = HTTP_GET; ph.handler = photoHandler;
    httpd_register_uri_handler(s_stream, &ph);
  }

#if DEBUG_SERIAL
  Serial.printf("Wi-Fi %s, сторінка: %s, LittleFS: %s\n", s_staMode ? "роутер" : "точка доступу",
                webUrl().c_str(), s_fsOk ? "ok" : "помилка");
#endif
}
