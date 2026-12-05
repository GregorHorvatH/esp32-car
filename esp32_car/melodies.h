#pragma once
#include <Arduino.h>

// Мелодії перенесено зі скетчу ir_car_rtos (виправлені й відібрані власником).

// Частоти нот (Гц), 0 = пауза. S = дієз (N_CS4 = до-дієз), B після літери = бемоль (N_EB4 = мі-бемоль)
enum : uint16_t {
  REST = 0,
  N_C3 = 131, N_CS3 = 139, N_DB3 = 139, N_D3 = 147, N_DS3 = 156, N_EB3 = 156, N_E3 = 165, N_F3 = 175, N_FS3 = 185, N_GB3 = 185, N_G3 = 196, N_GS3 = 208, N_AB3 = 208, N_A3 = 220, N_AS3 = 233, N_BB3 = 233, N_B3 = 247,
  N_C4 = 262, N_CS4 = 277, N_DB4 = 277, N_D4 = 294, N_DS4 = 311, N_EB4 = 311, N_E4 = 330, N_F4 = 349, N_FS4 = 370, N_GB4 = 370, N_G4 = 392, N_GS4 = 415, N_AB4 = 415, N_A4 = 440, N_AS4 = 466, N_BB4 = 466, N_B4 = 494,
  N_C5 = 523, N_CS5 = 554, N_DB5 = 554, N_D5 = 587, N_DS5 = 622, N_EB5 = 622, N_E5 = 659, N_F5 = 698, N_FS5 = 740, N_GB5 = 740, N_G5 = 784, N_GS5 = 831, N_AB5 = 831, N_A5 = 880, N_AS5 = 932, N_BB5 = 932, N_B5 = 988,
  N_C6 = 1047, N_CS6 = 1109, N_DB6 = 1109, N_D6 = 1175, N_DS6 = 1245, N_EB6 = 1245, N_E6 = 1319, N_F6 = 1397, N_G6 = 1568,
};

// Нота: частота + тривалість (4 = чверть, 8 = восьма, 16 = шістнадцята, 2 = половина, 1 = ціла)
// Від'ємне значення = нота з крапкою (-4 = чверть з крапкою, у 1,5 раза довша)
// ВАЖЛИВО: паузи між нотами в даних НЕ потрібні — програвач сам робить артикуляцію (див. musicTask).
// REST вказуємо лише там, де в музиці є справжня пауза.
struct Note { uint16_t freq; int8_t div; };

// gapPct — артикуляція: % тривалості ноти, який займає «відрив» перед наступною нотою
//   (невелике число = легато, велике = стакато). Обмежується 45 мс. Для повтору тієї ж ноти
//   відрив автоматично збільшується, інакше вони зливаються в одну довгу.
struct Track { const char *name; uint16_t bpm; uint8_t gapPct; const Note *notes; size_t len; };

// Star Wars — Imperial March
const Note IMPERIAL_MARCH[] = {
  {N_G4, 4}, {N_G4, 4}, {N_G4, 4}, {N_EB4, -8}, {N_BB4, 16}, {N_G4, 4}, {N_EB4, -8}, {N_BB4, 16}, {N_G4, 2}, {REST, 8},
  {N_D5, 4}, {N_D5, 4}, {N_D5, 4}, {N_EB5, -8}, {N_BB4, 16}, {N_GB4, 4}, {N_EB4, -8}, {N_BB4, 16}, {N_G4, 2}, {REST, 8},
  {N_G5, 4}, {N_G4, -8}, {N_G4, 16}, {N_G5, 4}, {N_GB5, -8}, {N_F5, 16}, {N_E5, 16}, {N_EB5, 16}, {N_E5, 8},
  {REST, 8}, {N_AB4, 8}, {N_DB5, 4}, {N_C5, -8}, {N_B4, 16}, {N_BB4, 16}, {N_A4, 16}, {N_BB4, 8},
  {REST, 8}, {N_EB4, 8}, {N_GB4, 4}, {N_EB4, -8}, {N_BB4, 16}, {N_G4, 4}, {N_EB4, -8}, {N_BB4, 16}, {N_G4, 2},
  {REST, 4},
};

// Star Wars — Main Theme (Bb мажор; високі октави — на п'єзо звучить чистіше)
const Note MAIN_THEME[] = {
  {N_BB4, 8}, {N_BB4, 8}, {N_BB4, 8},
  {N_F5, 2}, {N_C6, 2},
  {N_BB5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F6, 2}, {N_C6, 4},
  {N_BB5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F6, 2}, {N_C6, 4},
  {N_BB5, 8}, {N_A5, 8}, {N_BB5, 8}, {N_G5, 2}, {N_C5, 8}, {N_C5, 8}, {N_C5, 8},

  {N_F5, 2}, {N_C6, 2},
  {N_BB5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F6, 2}, {N_C6, 4},
  {N_BB5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F6, 2}, {N_C6, 4},
  {N_BB5, 8}, {N_A5, 8}, {N_BB5, 8}, {N_G5, 2}, {N_C5, -8}, {N_C5, 16},

  {N_D5, -4}, {N_D5, 8}, {N_BB5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F5, 8},
  {N_F5, 8}, {N_G5, 8}, {N_A5, 8}, {N_G5, 4}, {N_D5, 8}, {N_E5, 4}, {N_C5, -8}, {N_C5, 16},
  {N_D5, -4}, {N_D5, 8}, {N_BB5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F5, 8},
  {N_F5, 8}, {N_G5, 8}, {N_A5, 8}, {N_G5, 4}, {N_D5, 8}, {N_E5, 4}, {N_C6, -8}, {N_C6, 16},
  {N_F6, 2}, {REST, 4},
};

// Pirates of the Caribbean — He's a Pirate (ля мінор)
const Note PIRATES_CARIBBEAN[] = {
  {N_E4, 8}, {N_G4, 8},
  {N_A4, 4}, {N_A4, 8}, {REST, 8}, {N_A4, 8}, {N_B4, 8}, {N_C5, 4}, {N_C5, 8}, {REST, 8},
  {N_C5, 8}, {N_D5, 8}, {N_B4, 4}, {N_B4, 8}, {REST, 8}, {N_A4, 8}, {N_G4, 8}, {N_A4, 4}, {REST, 8},
  {N_E4, 8}, {N_G4, 8},
  {N_A4, 4}, {N_A4, 8}, {REST, 8}, {N_A4, 8}, {N_B4, 8}, {N_C5, 4}, {N_C5, 8}, {REST, 8},
  {N_C5, 8}, {N_D5, 8}, {N_B4, 4}, {N_B4, 8}, {REST, 8}, {N_A4, 8}, {N_G4, 8}, {N_A4, -4}, {REST, 8},
  {N_E4, 8}, {N_G4, 8},
  {N_A4, 4}, {N_A4, 8}, {REST, 8}, {N_A4, 8}, {N_C5, 8}, {N_D5, 4}, {N_D5, 8}, {REST, 8},
  {N_D5, 8}, {N_E5, 8}, {N_F5, 4}, {N_F5, 8}, {REST, 8}, {N_E5, 8}, {N_D5, 8}, {N_E5, 8}, {N_A4, 4}, {REST, 8},
  {N_A4, 8}, {N_B4, 8}, {N_C5, 4}, {N_C5, 8}, {REST, 8}, {N_D5, 4}, {N_E5, 8}, {N_A4, 4}, {REST, 8},
  {N_A4, 8}, {N_C5, 8}, {N_B4, 4}, {N_B4, 8}, {REST, 8}, {N_C5, 8}, {N_A4, 8}, {N_B4, 4}, {REST, 4},
};

// Terminator 2 — Main Theme (наближена версія: ритм-ostinato + лірична тема)
const Note TERMINATOR_2[] = {
  // Ostinato (піднято на октаву, щоб було чутно): 4 такти
  {N_D4, 8}, {N_D4, 8}, {N_D4, 8}, {N_D4, 4}, {N_D4, 8}, {REST, 4},
  {N_D4, 8}, {N_D4, 8}, {N_D4, 8}, {N_D4, 4}, {N_D4, 8}, {REST, 4},
  {N_D4, 8}, {N_D4, 8}, {N_D4, 8}, {N_D4, 4}, {N_D4, 8}, {REST, 4},
  {N_D4, 8}, {N_D4, 8}, {N_D4, 8}, {N_D4, 4}, {N_D4, 8}, {REST, 4},

  {N_A4, -2}, {N_G4, 8}, {N_A4, 8}, {N_D5, 2}, {N_A4, 2},
  {N_G4, -2}, {N_F4, 8}, {N_G4, 8}, {N_E4, 2}, {N_C4, 2},
  {N_A4, -2}, {N_G4, 8}, {N_A4, 8}, {N_D5, 2}, {N_F5, 2},
  {N_E5, -2}, {N_D5, 8}, {N_C5, 8}, {N_D5, 1}, {REST, 4},

  {N_A4, -2}, {N_G4, 8}, {N_A4, 8}, {N_D5, 2}, {N_A4, 2},
  {N_G4, -2}, {N_F4, 8}, {N_G4, 8}, {N_E4, 2}, {N_C4, 2},
  {N_A4, -2}, {N_G4, 8}, {N_A4, 8}, {N_D5, 2}, {N_F5, 2},
  {N_E5, -2}, {N_C5, 8}, {N_E5, 8}, {N_D5, 1}, {REST, 4},
};

// Doom (E1M1 — At Doom's Gate)
const Note DOOM_E1M1[] = {
  {N_E3, 16}, {N_E3, 16}, {N_E4, 8}, {N_E3, 16}, {N_E3, 16}, {N_D4, 8}, {N_E3, 16}, {N_E3, 16},
  {N_C4, 8}, {N_E3, 16}, {N_E3, 16}, {N_BB3, 8}, {N_E3, 16}, {N_E3, 16}, {N_B3, 8}, {N_C4, 8},

  {N_E3, 16}, {N_E3, 16}, {N_E4, 8}, {N_E3, 16}, {N_E3, 16}, {N_D4, 8}, {N_E3, 16}, {N_E3, 16},
  {N_C4, 8}, {N_E3, 16}, {N_E3, 16}, {N_BB3, 2}, {REST, 8},

  {N_E3, 16}, {N_E3, 16}, {N_E4, 8}, {N_E3, 16}, {N_E3, 16}, {N_D4, 8}, {N_E3, 16}, {N_E3, 16},
  {N_C4, 8}, {N_E3, 16}, {N_E3, 16}, {N_BB3, 8}, {N_E3, 16}, {N_E3, 16}, {N_B3, 8}, {N_C4, 8},

  {N_A3, 16}, {N_A3, 16}, {N_A4, 8}, {N_A3, 16}, {N_A3, 16}, {N_G4, 8}, {N_A3, 16}, {N_A3, 16},
  {N_F4, 8}, {N_A3, 16}, {N_A3, 16}, {N_EB4, 8}, {N_A3, 16}, {N_A3, 16}, {N_E4, 8}, {N_F4, 8},

  {N_E3, 16}, {N_E3, 16}, {N_E4, 8}, {N_E3, 16}, {N_E3, 16}, {N_D4, 8}, {N_E3, 16}, {N_E3, 16},
  {N_C4, 8}, {N_E3, 16}, {N_E3, 16}, {N_BB3, 2}, {REST, 4},
};

// Mission: Impossible (розмір 5/4 = 3+3+2+2 восьмих)
const Note MISSION_IMPOSSIBLE[] = {
  {N_G4, -4}, {N_G4, -4}, {N_BB4, 4}, {N_C5, 4},
  {N_G4, -4}, {N_G4, -4}, {N_F4, 4}, {N_GB4, 4},
  {N_G4, -4}, {N_G4, -4}, {N_BB4, 4}, {N_C5, 4},
  {N_G4, -4}, {N_G4, -4}, {N_F4, 4}, {N_GB4, 4},

  {N_BB5, 8}, {N_G5, 8}, {N_D5, 2}, {REST, 4},
  {N_BB5, 8}, {N_G5, 8}, {N_DB5, 2}, {REST, 4},
  {N_BB5, 8}, {N_G5, 8}, {N_C5, 2}, {REST, 4},
  {N_BB4, 8}, {N_C5, 8}, {REST, 2}, {REST, 4},
};

// Harry Potter — Hedwig's Theme (ми мінор, 3/4)
const Note HARRY_POTTER[] = {
  {N_B4, 4},
  {N_E5, -4}, {N_G5, 8}, {N_FS5, 4}, {N_E5, 2}, {N_B5, 4}, {N_A5, -2}, {N_FS5, -2},
  {N_E5, -4}, {N_G5, 8}, {N_FS5, 4}, {N_DS5, 2}, {N_F5, 4}, {N_B4, -2}, {REST, 4},

  {N_B4, 4},
  {N_E5, -4}, {N_G5, 8}, {N_FS5, 4}, {N_E5, 2}, {N_B5, 4}, {N_D6, 2}, {N_CS6, 4},
  {N_C6, 2}, {N_GS5, 4}, {N_C6, -4}, {N_B5, 8}, {N_AS5, 4}, {N_FS5, 2}, {N_G5, 4}, {N_E5, -2}, {REST, 4},
};

// Game of Thrones
const Note GAME_OF_THRONES[] = {
  {N_G4, 8}, {N_C4, 8}, {N_EB4, 16}, {N_F4, 16}, {N_G4, 8}, {N_C4, 8}, {N_EB4, 16}, {N_F4, 16},
  {N_G4, 8}, {N_C4, 8}, {N_EB4, 16}, {N_F4, 16}, {N_G4, 8}, {N_C4, 8}, {N_EB4, 16}, {N_F4, 16},

  {N_G4, -4}, {N_C4, -4}, {N_EB4, 16}, {N_F4, 16}, {N_G4, 4}, {N_C4, -4}, {N_EB4, 16}, {N_F4, 16},
  {N_D4, 1},
  {N_F4, -4}, {N_BB3, -4}, {N_EB4, 16}, {N_D4, 16}, {N_F4, 4}, {N_BB3, -4}, {N_EB4, 16}, {N_D4, 16},
  {N_C4, 1}, {REST, 4},
};

// The Godfather (Хрещений батько)
const Note GODFATHER[] = {
  {N_E4, 8}, {N_A4, 8}, {N_C5, 8}, {N_B4, 8}, {N_A4, 8}, {N_C5, 8}, {N_A4, 8}, {N_B4, 8}, {N_A4, 8}, {N_F4, 8}, {N_G4, 8}, {N_E4, 2}, {REST, 8},
  {N_E4, 8}, {N_A4, 8}, {N_C5, 8}, {N_B4, 8}, {N_A4, 8}, {N_C5, 8}, {N_A4, 8}, {N_B4, 8}, {N_A4, 8}, {N_E4, 8}, {N_EB4, 8}, {N_D4, 2}, {REST, 8},
  {N_D4, 8}, {N_F4, 8}, {N_GS4, 8}, {N_B4, 2}, {REST, 8},
  {N_D4, 8}, {N_F4, 8}, {N_GS4, 8}, {N_A4, 2}, {REST, 8},
  {N_C4, 8}, {N_C4, 8}, {N_B4, 8}, {N_A4, 8}, {N_G4, 8}, {N_B4, 8}, {N_A4, 8}, {N_G4, 8}, {N_G4, 8}, {N_F4, 8}, {N_F4, 8}, {N_E4, 2}, {REST, 4},
};

// Pink Panther (Рожева пантера)
const Note PINK_PANTHER[] = {
  {N_DS4, 8}, {N_E4, -4}, {REST, 8}, {N_FS4, 8}, {N_G4, -4}, {REST, 8},
  {N_DS4, 8}, {N_E4, -8}, {N_FS4, -8}, {N_G4, -8}, {N_C5, 8}, {N_B4, -8}, {N_E4, -8}, {N_G4, -8}, {N_B4, -8},
  {N_BB4, 2}, {N_A4, 8}, {N_G4, 8}, {N_E4, 8}, {N_D4, 8},
  {N_E4, 2}, {REST, 4}, {REST, 8}, {N_DS4, 8},

  {N_E4, -4}, {REST, 8}, {N_FS4, 8}, {N_G4, -4}, {REST, 8},
  {N_DS4, 8}, {N_E4, -8}, {N_FS4, -8}, {N_G4, -8}, {N_C5, 8}, {N_B4, -8}, {N_G4, -8}, {N_B4, -8}, {N_E5, -8},
  {N_DS5, 2}, {REST, 4},
};

// Indiana Jones — Raiders March
const Note INDIANA_JONES[] = {
  {N_E4, -8}, {N_F4, 16}, {N_G4, 8}, {N_C5, 2}, {REST, 8},
  {N_D4, -8}, {N_E4, 16}, {N_F4, 2}, {REST, 4},
  {N_G4, -8}, {N_A4, 16}, {N_B4, 8}, {N_F5, 2}, {REST, 8},
  {N_A4, -8}, {N_B4, 16}, {N_C5, 4}, {N_D5, 4}, {N_E5, 4},

  {N_E4, -8}, {N_F4, 16}, {N_G4, 8}, {N_C5, 2}, {REST, 8},
  {N_D5, -8}, {N_E5, 16}, {N_F5, 2}, {REST, 4},
  {N_G4, -8}, {N_G4, 16}, {N_E5, 4}, {N_D5, -8}, {N_G4, 16},
  {N_E5, 4}, {N_D5, -8}, {N_G4, 16}, {N_F5, 4}, {N_E5, -8}, {N_D5, 16}, {N_C5, 2}, {REST, 4},
};

// Jurassic Park
const Note JURASSIC_PARK[] = {
  {N_BB4, 8}, {N_A4, 8}, {N_BB4, 2}, {N_F4, 4}, {N_EB4, 4},
  {N_BB4, 8}, {N_A4, 8}, {N_BB4, 2}, {N_F4, 4}, {N_EB4, 4},
  {N_BB4, 8}, {N_A4, 16}, {N_A4, 16}, {N_BB4, 2}, {N_F4, 4}, {N_BB4, 4},
  {N_A4, -2}, {REST, 4},

  {N_BB4, 8}, {N_A4, 8}, {N_BB4, 2}, {N_F4, 4}, {N_EB4, 4},
  {N_D5, 8}, {N_C5, 16}, {N_C5, 16}, {N_BB4, 2},
  {N_EB5, 4}, {N_D5, 4}, {N_BB4, 4}, {N_C5, -2}, {REST, 4},
};

// Super Mario Bros. — Main Theme
const Note SUPER_MARIO[] = {
  {N_E5, 8}, {N_E5, 8}, {REST, 8}, {N_E5, 8}, {REST, 8}, {N_C5, 8}, {N_E5, 8}, {REST, 8},
  {N_G5, 4}, {REST, 4}, {N_G4, 4}, {REST, 4},

  {N_C5, -4}, {N_G4, 8}, {REST, 4}, {N_E4, -4},
  {N_A4, 4}, {N_B4, 4}, {N_BB4, 8}, {N_A4, 4},
  {N_G4, -8}, {N_E5, -8}, {N_G5, -8}, {N_A5, 4}, {N_F5, 8}, {N_G5, 8},
  {REST, 8}, {N_E5, 4}, {N_C5, 8}, {N_D5, 8}, {N_B4, -4},
  {REST, 4},
};

// Super Mario Bros. — Underworld
const Note MARIO_UNDERWORLD[] = {
  {N_C4, 16}, {N_C5, 16}, {N_A3, 16}, {N_A4, 16}, {N_AS3, 16}, {N_AS4, 16}, {REST, 4},
  {N_C4, 16}, {N_C5, 16}, {N_A3, 16}, {N_A4, 16}, {N_AS3, 16}, {N_AS4, 16}, {REST, 4},
  {N_F3, 16}, {N_F4, 16}, {N_D3, 16}, {N_D4, 16}, {N_DS3, 16}, {N_DS4, 16}, {REST, 4},
  {N_F3, 16}, {N_F4, 16}, {N_D3, 16}, {N_D4, 16}, {N_DS3, 16}, {N_DS4, 16}, {REST, 8},
  {N_DS4, 12}, {N_D4, 12}, {N_CS4, 12}, {N_C4, 4}, {N_DS4, 4}, {N_D4, 4}, {N_GS3, 4}, {N_G3, 4}, {N_CS4, 4},
  {N_C4, 12}, {N_FS4, 12}, {N_F4, 12}, {N_E4, 12}, {N_AS4, 12}, {N_A4, 12},
  {N_GS4, 6}, {N_DS4, 6}, {N_B3, 6}, {N_AS3, 6}, {N_A3, 6}, {N_GS3, 6}, {REST, 4},
};

// Tetris — Коробейники
const Note TETRIS[] = {
  {N_E5, 4}, {N_B4, 8}, {N_C5, 8}, {N_D5, 4}, {N_C5, 8}, {N_B4, 8},
  {N_A4, 4}, {N_A4, 8}, {N_C5, 8}, {N_E5, 4}, {N_D5, 8}, {N_C5, 8},
  {N_B4, -4}, {N_C5, 8}, {N_D5, 4}, {N_E5, 4},
  {N_C5, 4}, {N_A4, 4}, {N_A4, 4}, {REST, 4},

  {REST, 8}, {N_D5, -4}, {N_F5, 8}, {N_A5, 4}, {N_G5, 8}, {N_F5, 8},
  {N_E5, -4}, {N_C5, 8}, {N_E5, 4}, {N_D5, 8}, {N_C5, 8},
  {N_B4, 4}, {N_B4, 8}, {N_C5, 8}, {N_D5, 4}, {N_E5, 4},
  {N_C5, 4}, {N_A4, 4}, {N_A4, 4}, {REST, 4},
};

// Mortal Kombat — Techno Syndrome
const Note MORTAL_KOMBAT[] = {
  {N_A4, 16}, {N_A4, 16}, {N_C5, 8}, {N_A4, 8}, {N_D5, 8}, {N_A4, 8}, {N_E5, 8}, {N_D5, 8},
  {N_C5, 16}, {N_C5, 16}, {N_E5, 8}, {N_C5, 8}, {N_G5, 8}, {N_C5, 8}, {N_E5, 8}, {N_C5, 8},
  {N_G4, 16}, {N_G4, 16}, {N_B4, 8}, {N_G4, 8}, {N_C5, 8}, {N_G4, 8}, {N_D5, 8}, {N_C5, 8},
  {N_F4, 16}, {N_F4, 16}, {N_A4, 8}, {N_F4, 8}, {N_C5, 8}, {N_F4, 8}, {N_C5, 8}, {N_B4, 8},

  {N_A4, 16}, {N_A4, 16}, {N_C5, 8}, {N_A4, 8}, {N_D5, 8}, {N_A4, 8}, {N_E5, 8}, {N_D5, 8},
  {N_C5, 16}, {N_C5, 16}, {N_E5, 8}, {N_C5, 8}, {N_G5, 8}, {N_C5, 8}, {N_E5, 8}, {N_C5, 8},
  {N_G4, 16}, {N_G4, 16}, {N_B4, 8}, {N_G4, 8}, {N_C5, 8}, {N_G4, 8}, {N_D5, 8}, {N_C5, 8},
  {N_F4, 4}, {N_E4, 4}, {N_D4, 2}, {REST, 4},
};

// The Legend of Zelda — Overworld
const Note ZELDA[] = {
  {N_BB4, 4}, {N_F4, -4}, {N_BB4, 8}, {N_BB4, 16}, {N_C5, 16}, {N_D5, 16}, {N_EB5, 16},
  {N_F5, 2}, {REST, 8}, {N_F5, 8}, {N_F5, 12}, {N_GB5, 12}, {N_AB5, 12},
  {N_BB5, 2}, {REST, 8}, {N_BB5, 8}, {N_BB5, 12}, {N_AB5, 12}, {N_GB5, 12},
  {N_AB5, -8}, {N_GB5, 16}, {N_F5, 2}, {N_F5, 4},
  {N_EB5, 8}, {N_EB5, 16}, {N_F5, 16}, {N_GB5, 2}, {N_F5, 8}, {N_EB5, 8},
  {N_DB5, 8}, {N_DB5, 16}, {N_EB5, 16}, {N_F5, 2}, {N_EB5, 8}, {N_DB5, 8},
  {N_C5, 8}, {N_C5, 16}, {N_D5, 16}, {N_E5, 2}, {N_G5, 4},
  {N_F5, 8}, {N_F4, 16}, {N_F4, 16}, {N_F4, 8}, {N_F4, 16}, {N_F4, 16}, {N_F4, 8}, {N_F4, 16}, {N_F4, 16}, {REST, 4},
};

// Pac-Man (Intro)
const Note PACMAN[] = {
  {N_B4, 16}, {N_B5, 16}, {N_FS5, 16}, {N_DS5, 16},
  {N_B5, 32}, {N_FS5, -16}, {N_DS5, 8}, {REST, 16},
  {N_C5, 16}, {N_C6, 16}, {N_G5, 16}, {N_E5, 16},
  {N_C6, 32}, {N_G5, -16}, {N_E5, 8}, {REST, 16},
  {N_B4, 16}, {N_B5, 16}, {N_FS5, 16}, {N_DS5, 16},
  {N_B5, 32}, {N_FS5, -16}, {N_DS5, 8}, {REST, 16},
  {N_DS5, 32}, {N_E5, 32}, {N_F5, 32},
  {N_F5, 32}, {N_FS5, 32}, {N_G5, 32},
  {N_G5, 32}, {N_GS5, 32}, {N_A5, 16}, {N_B5, 8}, {REST, 4},
};

// Nokia Tune (Gran Vals)
const Note NOKIA_TUNE[] = {
  {N_E5, 8}, {N_D5, 8}, {N_FS4, 4}, {N_GS4, 4},
  {N_CS5, 8}, {N_B4, 8}, {N_D4, 4}, {N_E4, 4},
  {N_B4, 8}, {N_A4, 8}, {N_CS4, 4}, {N_E4, 4},
  {N_A4, 2}, {REST, 4},
};

// a-ha — Take On Me
const Note TAKE_ON_ME[] = {
  {N_FS5, 8}, {N_FS5, 8}, {N_D5, 8}, {N_B4, 8}, {REST, 8}, {N_B4, 8}, {REST, 8}, {N_E5, 8},
  {REST, 8}, {N_E5, 8}, {REST, 8}, {N_E5, 8}, {N_GS5, 8}, {N_GS5, 8}, {N_A5, 8}, {N_B5, 8},
  {N_A5, 8}, {N_A5, 8}, {N_A5, 8}, {N_E5, 8}, {REST, 8}, {N_D5, 8}, {REST, 8}, {N_FS5, 8},
  {REST, 8}, {N_FS5, 8}, {REST, 8}, {N_FS5, 8}, {N_E5, 8}, {N_E5, 8}, {N_FS5, 8}, {N_E5, 8},
  {REST, 4},
};

// Bella Ciao
const Note BELLA_CIAO[] = {
  {N_E4, 8}, {N_A4, 8}, {N_B4, 8}, {N_C5, 8}, {N_A4, 2}, {REST, 8},
  {N_E4, 8}, {N_A4, 8}, {N_B4, 8}, {N_C5, 8}, {N_A4, 2}, {REST, 8},
  {N_E4, 8}, {N_A4, 8}, {N_B4, 8}, {N_C5, 4}, {N_B4, 8}, {N_A4, 8}, {N_C5, 4}, {N_B4, 8}, {N_A4, 8},
  {N_E5, 4}, {N_E5, 4}, {N_E5, 4}, {N_D5, 8}, {N_E5, 8}, {N_F5, 8}, {N_F5, -2}, {REST, 8},
  {N_F5, 8}, {N_E5, 8}, {N_D5, 8}, {N_F5, 8}, {N_E5, -2}, {REST, 8},
  {N_E5, 8}, {N_D5, 8}, {N_C5, 8}, {N_B4, 4}, {N_E5, 4}, {N_B4, 4}, {N_C5, 4}, {N_A4, 2}, {REST, 4},
};

// Coffin Dance (Astronomia)
const Note COFFIN_DANCE[] = {
  {N_F4, 4}, {N_F4, 8}, {N_C5, 8}, {N_BB4, 4}, {N_A4, 4}, {N_G4, 4}, {N_G4, 16}, {N_G4, 16}, {N_BB4, 4}, {N_A4, 8}, {N_G4, 8},
  {N_F4, 4}, {N_F4, 8}, {N_A5, 8}, {N_G5, 8}, {N_A5, 8}, {N_G5, 8}, {N_A5, 8}, {N_F4, 4}, {N_F4, 8}, {N_A5, 8}, {N_G5, 8}, {N_A5, 8}, {N_G5, 8}, {N_A5, 8},

  {N_A4, 16}, {N_A4, 16}, {N_A4, 16}, {N_A4, 16}, {N_C5, 16}, {N_C5, 16}, {N_C5, 16}, {N_C5, 16},
  {N_BB4, 16}, {N_BB4, 16}, {N_BB4, 16}, {N_BB4, 16}, {N_D5, 16}, {N_D5, 16}, {N_D5, 16}, {N_D5, 16},
  {N_F5, 16}, {N_F5, 16}, {N_F5, 16}, {N_F5, 16}, {N_F5, 16}, {N_F5, 16}, {N_F5, 16}, {N_F5, 16},
  {N_G4, 8}, {N_F4, 8}, {N_E4, 8}, {N_C4, 8}, {N_D4, 2}, {REST, 4},
};

// Бетховен — «До Елізи» (Für Elise, 3/8)
const Note FUR_ELISE[] = {
  {N_E5, 16}, {N_DS5, 16}, {N_E5, 16}, {N_DS5, 16}, {N_E5, 16}, {N_B4, 16}, {N_D5, 16}, {N_C5, 16}, {N_A4, 8},
  {REST, 16}, {N_C4, 16}, {N_E4, 16}, {N_A4, 16}, {N_B4, 8},
  {REST, 16}, {N_E4, 16}, {N_GS4, 16}, {N_B4, 16}, {N_C5, 8},
  {REST, 16}, {N_E4, 16}, {N_E5, 16}, {N_DS5, 16}, {N_E5, 16}, {N_DS5, 16}, {N_E5, 16}, {N_B4, 16}, {N_D5, 16}, {N_C5, 16}, {N_A4, 8},
  {REST, 16}, {N_C4, 16}, {N_E4, 16}, {N_A4, 16}, {N_B4, 8},
  {REST, 16}, {N_E4, 16}, {N_C5, 16}, {N_B4, 16}, {N_A4, 4}, {REST, 4},
};

// Моцарт — «Турецький марш» (Rondo Alla Turca)
const Note TURKISH_MARCH[] = {
  {N_B4, 16}, {N_A4, 16}, {N_GS4, 16}, {N_A4, 16}, {N_C5, 4},
  {N_D5, 16}, {N_C5, 16}, {N_B4, 16}, {N_C5, 16}, {N_E5, 4},
  {N_F5, 16}, {N_E5, 16}, {N_DS5, 16}, {N_E5, 16}, {N_B5, 16}, {N_A5, 16}, {N_GS5, 16}, {N_A5, 16}, {N_B5, 16}, {N_A5, 16}, {N_GS5, 16}, {N_A5, 16}, {N_C6, 4}, {REST, 8},
  {N_A5, 8}, {N_C6, 8}, {N_B5, 8}, {N_A5, 8}, {N_GS5, 8}, {N_A5, 8}, {N_B5, 8}, {N_A5, 8}, {N_GS5, 8}, {N_A5, 8}, {N_B5, 8}, {N_A5, 8}, {N_GS5, 8}, {N_FS5, 8}, {N_E5, 4}, {REST, 4},
};

// Jingle Bells
const Note JINGLE_BELLS[] = {
  {N_E5, 8}, {N_E5, 8}, {N_E5, 4}, {N_E5, 8}, {N_E5, 8}, {N_E5, 4},
  {N_E5, 8}, {N_G5, 8}, {N_C5, -8}, {N_D5, 16}, {N_E5, 2}, {REST, 8},
  {N_F5, 8}, {N_F5, 8}, {N_F5, -8}, {N_F5, 16}, {N_F5, 8}, {N_E5, 8}, {N_E5, 8}, {N_E5, 16}, {N_E5, 16},
  {N_E5, 8}, {N_D5, 8}, {N_D5, 8}, {N_E5, 8}, {N_D5, 4}, {N_G5, 4},

  {N_E5, 8}, {N_E5, 8}, {N_E5, 4}, {N_E5, 8}, {N_E5, 8}, {N_E5, 4},
  {N_E5, 8}, {N_G5, 8}, {N_C5, -8}, {N_D5, 16}, {N_E5, 2}, {REST, 8},
  {N_F5, 8}, {N_F5, 8}, {N_F5, -8}, {N_F5, 16}, {N_F5, 8}, {N_E5, 8}, {N_E5, 8}, {N_E5, 16}, {N_E5, 16},
  {N_G5, 8}, {N_G5, 8}, {N_F5, 8}, {N_D5, 8}, {N_C5, 2}, {REST, 4},
};

// We Wish You a Merry Christmas (фа мажор)
const Note MERRY_CHRISTMAS[] = {
  {N_C5, 4},
  {N_F5, 4}, {N_F5, 8}, {N_G5, 8}, {N_F5, 8}, {N_E5, 8}, {N_D5, 4}, {N_D5, 4}, {N_D5, 4},
  {N_G5, 4}, {N_G5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F5, 8}, {N_E5, 4}, {N_C5, 4}, {N_C5, 4},
  {N_A5, 4}, {N_A5, 8}, {N_BB5, 8}, {N_A5, 8}, {N_G5, 8}, {N_F5, 4}, {N_D5, 4}, {N_C5, 8}, {N_C5, 8},
  {N_D5, 4}, {N_G5, 4}, {N_E5, 4}, {N_F5, 2}, {REST, 4},
};

#define TRACK(name, bpm, gapPct, arr) { name, bpm, gapPct, arr, sizeof(arr) / sizeof(arr[0]) }
const Track TRACKS[] = {
  // Фільми та серіали
  TRACK("Imperial March",     104,  8, IMPERIAL_MARCH),
  TRACK("Star Wars Main",     108,  6, MAIN_THEME),
  TRACK("Pirates",            130,  8, PIRATES_CARIBBEAN),
  TRACK("Terminator 2",       100, 10, TERMINATOR_2),
  TRACK("Mission Impossible", 150,  8, MISSION_IMPOSSIBLE),
  TRACK("Harry Potter",       125,  6, HARRY_POTTER),
  TRACK("Game of Thrones",     95,  8, GAME_OF_THRONES),
  TRACK("Godfather",           80,  6, GODFATHER),
  TRACK("Pink Panther",       120,  8, PINK_PANTHER),
  TRACK("Indiana Jones",      130,  8, INDIANA_JONES),
  TRACK("Jurassic Park",       85,  6, JURASSIC_PARK),

  // Ігри
  TRACK("Doom E1M1",          150, 15, DOOM_E1M1),
  TRACK("Super Mario",        190,  8, SUPER_MARIO),
  TRACK("Mario Underworld",   100,  8, MARIO_UNDERWORLD),
  TRACK("Tetris",             145,  8, TETRIS),
  TRACK("Mortal Kombat",      135, 10, MORTAL_KOMBAT),
  TRACK("Zelda",              130,  8, ZELDA),
  TRACK("Pac-Man",            105,  6, PACMAN),
  TRACK("Nokia Tune",         180,  8, NOKIA_TUNE),

  // Пісні та класика
  TRACK("Take On Me",         140,  8, TAKE_ON_ME),
  TRACK("Bella Ciao",         130,  8, BELLA_CIAO),
  TRACK("Coffin Dance",       126, 10, COFFIN_DANCE),
  TRACK("Fur Elise",          140,  6, FUR_ELISE),
  TRACK("Turkish March",      125,  6, TURKISH_MARCH),
  TRACK("Jingle Bells",       140,  8, JINGLE_BELLS),
  TRACK("Merry Christmas",    140,  8, MERRY_CHRISTMAS),
};
constexpr int TRACK_COUNT = sizeof(TRACKS) / sizeof(TRACKS[0]);
