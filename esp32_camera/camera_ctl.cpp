#include "camera_ctl.h"
#include <Preferences.h>
#include "config.h"

// LEDC: камера займає канал 0 (таймер 0) під тактовий сигнал XCLK,
// підсвітка — канал 4 (таймер 2), щоб не заважати.
static constexpr uint8_t  LIGHT_CHANNEL = 4;
static constexpr uint32_t LIGHT_FREQ    = 5000;

static uint8_t s_light = 0;
static bool s_vflip = true;      // OV3660 у цьому модулі за замовчуванням дає перевернуту картинку
static bool s_hmirror = false;
static Preferences s_prefs;
static void paramsBegin();
static int8_t s_preset = -1;             // поточний пресет зображення, -1 — вручну

static void applyOrientation() {
  sensor_t *s = esp_camera_sensor_get();
  if (!s) return;
  s->set_vflip(s, s_vflip);
  s->set_hmirror(s, s_hmirror);
}

static camera_config_t makeConfig(size_t fbCount) {
  camera_config_t c = {};
  c.pin_pwdn = 32;  c.pin_reset = -1; c.pin_xclk = 0;
  c.pin_sccb_sda = 26; c.pin_sccb_scl = 27;
  c.pin_d7 = 35; c.pin_d6 = 34; c.pin_d5 = 39; c.pin_d4 = 36;
  c.pin_d3 = 21; c.pin_d2 = 19; c.pin_d1 = 18; c.pin_d0 = 5;
  c.pin_vsync = 25; c.pin_href = 23; c.pin_pclk = 22;
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0;
  c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = CAMERA_BUF_FRAMESIZE;   // буфер виділяється під цей розмір (див. config.h)
  c.jpeg_quality = CAMERA_JPEG_QUALITY;
  c.fb_count = fbCount;
  c.fb_location = CAMERA_FB_IN_DRAM;     // PSRAM на цьому модулі немає
  // Один буфер + зйомка лише на запит: драйвер (його задача на ядрі 0) не крутиться безперервно
  // і не забирає процесор у Wi-Fi
  c.grab_mode = fbCount > 1 ? CAMERA_GRAB_LATEST : CAMERA_GRAB_WHEN_EMPTY;
  return c;
}

// Налаштування сенсора після запуску драйвера: рекомендовані для OV3660, орієнтація, збережені параметри
static void sensorSetup() {
  sensor_t *s = esp_camera_sensor_get();
  if (s->id.PID == OV3660_PID) {         // рекомендовані налаштування для OV3660
    s->set_brightness(s, 1);
    s->set_saturation(s, -2);
  }
  applyOrientation();
  paramsBegin();
}

bool cameraBegin() {
  // Два буфери — плавніше відео; якщо пам'яті не вистачить, працюємо з одним
  camera_config_t c = makeConfig(CAMERA_FB_COUNT);
  if (esp_camera_init(&c) != ESP_OK) {
    esp_camera_deinit();
    c = makeConfig(1);
    if (esp_camera_init(&c) != ESP_OK) return false;
  }

  s_prefs.begin("camera", false);
  s_vflip = s_prefs.getBool("vflip", s_vflip);
  s_hmirror = s_prefs.getBool("hmirror", s_hmirror);
  sensorSetup();
  cameraSetFrameSize(CAMERA_START_FRAMESIZE);

  ledcAttachChannel(PIN_LIGHT, LIGHT_FREQ, 8, LIGHT_CHANNEL);
  ledcWrite(PIN_LIGHT, 0);
  return true;
}

// ---------- Налаштування зображення ----------
struct Param {
  const char *name;
  int8_t min, max;
  int (*set)(sensor_t *, int);
  int (*get)(const sensor_t *);
  int8_t def;          // значення після старту сенсора (заповнюється в cameraBegin)
  bool ok;             // сенсор підтримує
};

static int setGain(sensor_t *s, int v) { return s->set_gainceiling(s, (gainceiling_t)v); }

static Param s_params[] = {
  {"bright",  -2, 2, [](sensor_t *s, int v) { return s->set_brightness(s, v); },     [](const sensor_t *s) { return (int)s->status.brightness; }},
  {"contrast",-2, 2, [](sensor_t *s, int v) { return s->set_contrast(s, v); },       [](const sensor_t *s) { return (int)s->status.contrast; }},
  {"sat",     -2, 2, [](sensor_t *s, int v) { return s->set_saturation(s, v); },     [](const sensor_t *s) { return (int)s->status.saturation; }},
  {"sharp",   -2, 2, [](sensor_t *s, int v) { return s->set_sharpness(s, v); },      [](const sensor_t *s) { return (int)s->status.sharpness; }},
  {"ae",      -2, 2, [](sensor_t *s, int v) { return s->set_ae_level(s, v); },       [](const sensor_t *s) { return (int)s->status.ae_level; }},
  {"gain",     0, 6, setGain,                                                         [](const sensor_t *s) { return (int)s->status.gainceiling; }},
  {"effect",   0, 6, [](sensor_t *s, int v) { return s->set_special_effect(s, v); }, [](const sensor_t *s) { return (int)s->status.special_effect; }},
  {"wb",       0, 4, [](sensor_t *s, int v) { return s->set_wb_mode(s, v); },        [](const sensor_t *s) { return (int)s->status.wb_mode; }},
  {"quality",  8, 30,[](sensor_t *s, int v) { return s->set_quality(s, v); },        [](const sensor_t *s) { return (int)s->status.quality; }},
};

static Param *findParam(const char *name) {
  for (Param &p : s_params) if (!strcmp(p.name, name)) return &p;
  return nullptr;
}

// Запам'ятати стандартні значення і застосувати збережені
static void paramsBegin() {
  sensor_t *s = esp_camera_sensor_get();
  for (Param &p : s_params) {
    p.def = constrain(p.get(s), p.min, p.max);
    p.ok = p.set(s, p.def) == 0;        // пробний запис: чи підтримує сенсор
    if (p.ok && s_prefs.isKey(p.name)) p.set(s, constrain((int)s_prefs.getChar(p.name), p.min, p.max));
  }
  s_preset = s_prefs.getChar("preset", -1);
}

// ---------- Пресети ----------
// Назви — на сторінці (той самий порядок!). Спершу все до стандартних, потім своє.
struct PresetVal { const char *k; int8_t v; };
struct Preset { PresetVal v[6]; };
static const Preset s_presets[] = {
  {{}},                                                                          // Стандарт
  {{{"sat", 1}, {"contrast", 1}, {"sharp", 2}, {"bright", 0}}},                 // Соковито
  {{{"sharp", 2}, {"contrast", 2}, {"sat", -1}, {"quality", 10}}},              // Чітко
  {{{"bright", 2}, {"ae", 2}, {"gain", 6}, {"contrast", -1}, {"quality", 14}}}, // Темрява
  {{{"effect", 2}, {"contrast", 2}, {"sharp", 2}, {"bright", 0}}},              // Нуар
  {{{"effect", 6}, {"contrast", 1}, {"sat", 0}}},                               // Ретро
  {{{"effect", 4}, {"bright", 2}, {"ae", 2}, {"contrast", 2}, {"gain", 6}}},    // Нічне бачення
  {{{"quality", 24}, {"sharp", 0}}},                                            // Швидко
};
static constexpr int PRESET_COUNT = sizeof(s_presets) / sizeof(s_presets[0]);

static void setPresetIndex(int i) {
  if (s_preset == i) return;
  s_preset = i;
  s_prefs.putChar("preset", (int8_t)i);
}

static bool setParam(sensor_t *s, const char *name, int value);
static void resetParams(sensor_t *s);

bool cameraApplyPreset(int i) {
  sensor_t *s = esp_camera_sensor_get();
  if (!s || i < 0 || i >= PRESET_COUNT) return false;
  resetParams(s);
  for (const PresetVal &v : s_presets[i].v) if (v.k) setParam(s, v.k, v.v);
  setPresetIndex(i);
  return true;
}

void cameraNextPreset() { cameraApplyPreset(s_preset < 0 ? 0 : (s_preset + 1) % PRESET_COUNT); }
int cameraPreset() { return s_preset; }

bool cameraSetParam(const char *name, int value) {
  sensor_t *s = esp_camera_sensor_get();
  if (!s) return false;
  if (!strcmp(name, "reset")) return cameraApplyPreset(0);
  setPresetIndex(-1);                      // змінили вручну — це вже не пресет
  return setParam(s, name, value);
}

static void resetParams(sensor_t *s) {
  for (Param &p : s_params) {
    if (!p.ok) continue;
    p.set(s, p.def);
    s_prefs.remove(p.name);
  }
}

static bool setParam(sensor_t *s, const char *name, int value) {
  Param *p = findParam(name);
  if (!p || !p->ok) return false;
  value = constrain(value, p->min, p->max);
  if (p->set(s, value) != 0) return false;
  if (value == p->def) s_prefs.remove(p->name);
  else s_prefs.putChar(p->name, (int8_t)value);
  return true;
}

size_t cameraParamsJson(char *buf, size_t cap) {
  sensor_t *s = esp_camera_sensor_get();
  size_t len = 0;
  if (cap < 3) return 0;
  buf[len++] = '{';
  for (Param &p : s_params) {
    if (!s || !p.ok) continue;
    int n = snprintf(buf + len, cap - len, "%s\"%s\":%d", len > 1 ? "," : "", p.name, p.get(s));
    if (n < 0 || len + n >= cap - 1) break;
    len += n;
  }
  buf[len++] = '}';
  buf[len] = 0;
  return len;
}

bool cameraSetFrameSize(framesize_t fs) {
  if (fs > CAMERA_MAX_FRAMESIZE) return false;
  sensor_t *s = esp_camera_sensor_get();
  return s && s->set_framesize(s, fs) == 0;
}

framesize_t cameraFrameSize() {
  sensor_t *s = esp_camera_sensor_get();
  return s ? s->status.framesize : FRAMESIZE_INVALID;
}

const char *cameraFrameSizeName(framesize_t fs) {
  switch (fs) {
    case FRAMESIZE_QQVGA: return "160x120";
    case FRAMESIZE_HQVGA: return "240x176";
    case FRAMESIZE_QVGA:  return "320x240";
    case FRAMESIZE_CIF:   return "400x296";
    case FRAMESIZE_HVGA:  return "480x320";
    case FRAMESIZE_VGA:   return "640x480";
    default:              return "?";
  }
}

void cameraToggleVFlip() {
  s_vflip = !s_vflip;
  s_prefs.putBool("vflip", s_vflip);
  applyOrientation();
}

void cameraToggleHMirror() {
  s_hmirror = !s_hmirror;
  s_prefs.putBool("hmirror", s_hmirror);
  applyOrientation();
}

bool cameraVFlip() { return s_vflip; }
bool cameraHMirror() { return s_hmirror; }

static uint8_t s_lightOn = 255;          // до якого рівня вмикати кнопкою

void lightToggle() { lightSet(s_light ? 0 : s_lightOn); }

void lightSet(uint8_t level) {
  if (level) s_lightOn = level;
  s_light = level;
  ledcWrite(PIN_LIGHT, level);
}

uint8_t lightLevel() { return s_light; }
