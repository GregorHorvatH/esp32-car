#pragma once
#include <Arduino.h>
#include "remote.h"

// Програвач мелодій на пасивному зумері (окрема задача FreeRTOS).
void musicBegin(uint8_t buzzerPin, float duty);
void musicPlayOrNext();   // нічого не грає -> грати; грає -> наступний трек
void musicPrev();         // попередній трек (і грати)
void musicPlay(int track);// конкретний трек, 0..musicTrackCount()-1
void musicStop();
// Гудок: звучить HORN_HOLD_MS після останнього виклику — викликати повторно, доки тримають кнопку.
// Грає поверх мелодії, мелодія при цьому не зупиняється.
void musicHorn();

const char *musicTrackName(int track);   // назва треку (для метрик)
int musicTrackCount();
void musicTracksJson(JsonBuf &j);        // "tracks":["...",...]
