#pragma once
#include <Arduino.h>
#include <esp_http_server.h>

// Оновлення прошивки машинки через камеру.
//   1. POST http://<камера>/car/update  (тіло — .bin машинки) -> файл пишеться у вільний
//      слот прошивки камери (сама камера при цьому не змінюється)
//   2. задача передає його машинці по UART: шматки base64 з підтвердженнями й повторами,
//      на час передачі швидкість піднімається до CAR_OTA_BAUD
//   3. машинка перевіряє MD5 усього файлу і лише тоді перемикається на нову прошивку
//   GET /car/status — стан у JSON (те саме, що поле "carota" у метриках)
void carOtaBegin(httpd_handle_t server);
void carOtaOnReply(const char *line);        // рядки "U ..." від машинки (з link.cpp)
size_t carOtaJson(char *buf, size_t cap);
bool carOtaBusy();
