#pragma once
#include <Arduino.h>

// Плейліст багатоголосих пісень на зумері (як у старих приставках): 4 голоси прямокутною хвилею
// (мелодія, бас, два акомпанементи) і ударні — «бочка» та шум. Пісні — song_data.h
// (tools/gen_song.py з MIDI за списком tools/songs.json). Звук — через pcm_out. Гудок звучить поверх пісні.
void synthBegin(float gain);
void synthPlay(int n = -1);  // грати пісню n (-1 — поточну); якщо вже грає — перейти на n
void synthToggle();          // не грає — почати; грає — зупинити
void synthNext();            // наступна / попередня пісня (грає — одразу перейти)
void synthPrev();
void synthStop();
bool synthPlaying();
int synthSong();             // поточна пісня
int synthSongCount();
uint32_t synthPosMs();       // позиція в пісні, мс (0 — не грає)
const char *synthTitle(int n);
uint32_t synthLenMs(int n);
uint8_t synthMuted();
uint8_t synthStopReason();   // 0 не грала, 1 дограла, 2 зупинили, 3 вихід не приймав звук, 4 вихід не відкрився
void synthMute(uint8_t mask);   // біт = канал вимкнено: 0 мелодія, 1 бас, 2–3 акомпанемент, 4 бочка, 5 шум
