#pragma once
#include <Arduino.h>
#include <esp_camera.h>

// Камера OV3660 (схема підключення AI-Thinker ESP32-CAM) і світлодіод-підсвітка.
// Орієнтація картинки (віддзеркалення) зберігається у флеші й відновлюється при старті.

bool cameraBegin();                       // false — камера не відповіла

bool cameraSetFrameSize(framesize_t fs);  // не більше CAMERA_MAX_FRAMESIZE
framesize_t cameraFrameSize();
const char *cameraFrameSizeName(framesize_t fs);

void cameraToggleVFlip();                 // догори дриґом
void cameraToggleHMirror();               // дзеркально
bool cameraVFlip();
bool cameraHMirror();

// Налаштування зображення (зберігаються у флеші). name: bright, contrast, sat, sharp,
// effect (0 звичайно,1 негатив,2 ч/б,3 червоний,4 зелений,5 синій,6 сепія),
// wb (0 авто,1 сонце,2 хмарно,3 офіс,4 дім), ae (експозиція), gain (0..6 межа підсилення),
// quality (JPEG 8..30, менше = краще).  name "reset" — повернути все до стандартних.
bool cameraSetParam(const char *name, int value);
// JSON-об'єкт {"bright":1,...} лише з параметрами, які підтримує сенсор
size_t cameraParamsJson(char *buf, size_t cap);
// Пресети зображення (список — у camera_ctl.cpp, назви — на сторінці). -1 = налаштовано вручну.
bool cameraApplyPreset(int i);
void cameraNextPreset();                  // по колу: після останнього — перший
int cameraPreset();

void lightSet(uint8_t level);             // 0 = вимк., 255 = максимум
uint8_t lightLevel();
void lightToggle();                       // вимк. <-> останній ненульовий рівень (спершу максимум)
