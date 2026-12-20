#pragma once
#include <Arduino.h>

// Багатоголоса пісня на зумері (як у старих приставках): 4 голоси прямокутною хвилею
// (мелодія, бас, піано, хор) і ударні — «бочка» та шум. Ноти — song_data.h (tools/gen_song.py з MIDI).
// Звук — через pcm_out. Гудок звучить поверх пісні.
void synthBegin(float gain);
void synthToggle();          // не грає — почати; грає — зупинити
void synthStop();
bool synthPlaying();
