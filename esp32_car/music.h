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
// Пін зумера на час мови (speech.cpp): віддати / забрати назад у LEDC
void musicReleasePin();
void musicSilence();      // зупинити мелодію, не чіпаючи пісню synth.cpp
bool musicHornHeld();     // гудок зараз тримають (synth.cpp грає його поверх пісні)
void musicAttachPin();

const char *musicTrackName(int track);   // назва треку (для метрик)
int musicTrackCount();
void musicTracksJson(JsonBuf &j);        // "tracks":["...",...]
