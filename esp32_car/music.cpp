#include "music.h"
#include "melodies.h"
#include "telemetry.h"
#include "synth.h"

// Зумер на каналі 8 — це група таймерів 1, повністю окремо від серво (група 0),
// тому зміна частоти ноти не впливає на серво.
static constexpr uint8_t BUZZER_CHANNEL = 8;
static constexpr uint8_t BUZZER_BITS    = 10;

// Гудок: два тони по черзі — схоже на клаксон. Звучить, доки його «підтримують» (musicHorn)
static constexpr uint16_t HORN_F1 = 392, HORN_F2 = 466;
static constexpr uint32_t HORN_HOLD_MS = 250;     // скільки звучить після останнього musicHorn()
static constexpr uint32_t HORN_SWAP_MS = 25;

enum Op : uint8_t { OP_NEXT, OP_PREV, OP_PLAY, OP_STOP, OP_HORN };
struct Cmd { Op op; int16_t arg; };

static QueueHandle_t s_queue = nullptr;
static uint8_t s_pin = 0;
static uint32_t s_duty = 0;
static uint16_t s_noteFreq = REST;                 // що зараз має грати мелодія
static volatile bool s_hornOn = false;
static volatile uint32_t s_hornUntil = 0;

static volatile bool s_released = false;   // пін зараз у мови — LEDC не чіпаємо
static void out(uint16_t freq) {
  if (s_released) return;                         // пін зараз у мови (speech.cpp)
  if (freq == REST) {
    ledcWrite(s_pin, 0);
  } else {
    ledcChangeFrequency(s_pin, freq, BUZZER_BITS);
    ledcWrite(s_pin, s_duty);
  }
}

// Нота мелодії; поки гуде гудок — лише запам'ятовується
static void buzzerTone(uint16_t freq) {
  s_noteFreq = freq;
  if (!s_hornOn) out(freq);
}

// Таймінг — за абсолютними «дедлайнами»: кожна нота починається рівно там, де закінчилась
// попередня, тому похибки не накопичуються і темп не «пливе».
// Артикуляція: нота звучить (тривалість - відрив), потім короткий відрив до наступної.
//  - різні ноти: відрив gapPct % (макс. 45 мс) — майже легато
//  - та сама нота підряд: відрив мінімум 25 %, ≥15 мс — повтори лишаються окремими
//  - пауза (REST): без додаткового відриву
// Гудок звучить поверх мелодії: мелодія йде далі беззвучно і знову чутна, щойно гудок відпустили.
static void musicTask(void *) {
  int track = 0;
  size_t pos = 0;
  bool playing = false;
  bool hornPhase = false;
  TickType_t noteStart = 0;

  auto start = [&](int t) {
    track = (t % TRACK_COUNT + TRACK_COUNT) % TRACK_COUNT;
    pos = 0;
    playing = true;
    telemetry.musicTrack = track;
    noteStart = xTaskGetTickCount();
  };

  // Чекає до моменту t. true — прийшла команда, що змінила трек (треба почати цикл знову).
  auto waitUntil = [&](TickType_t t) -> bool {
    for (;;) {
      if (s_hornOn && (int32_t)(millis() - s_hornUntil) >= 0) {   // гудок відпустили
        s_hornOn = false;
        telemetry.horn = 0;
        out(s_noteFreq);
      }
      TickType_t now = xTaskGetTickCount();
      if ((int32_t)(t - now) <= 0) return false;
      TickType_t left = t - now;
      TickType_t wait = s_hornOn ? min(left, pdMS_TO_TICKS(HORN_SWAP_MS)) : left;
      Cmd c;
      if (xQueueReceive(s_queue, &c, wait) != pdTRUE) {
        if (s_hornOn) { hornPhase = !hornPhase; out(hornPhase ? HORN_F1 : HORN_F2); }
        continue;
      }
      switch (c.op) {
        case OP_HORN:
          if (!s_hornOn) { s_hornOn = true; telemetry.horn = 1; out(HORN_F1); }
          continue;
        case OP_NEXT: start(playing ? track + 1 : track); break;
        case OP_PREV: start(track - 1); break;
        case OP_PLAY: if (c.arg < 0 || c.arg >= TRACK_COUNT) continue; start(c.arg); break;
        case OP_STOP:
          playing = false;
          pos = 0;
          telemetry.musicTrack = -1;
          break;
      }
      buzzerTone(REST);
      return true;
    }
  };

  for (;;) {
    if (!playing) {                            // нічого не грає — чекаємо команду
      waitUntil(xTaskGetTickCount() + pdMS_TO_TICKS(60000));
      continue;
    }
    const Track &tr = TRACKS[track];
    if (pos >= tr.len) {                       // трек закінчився
      buzzerTone(REST);
      playing = false;
      telemetry.musicTrack = -1;
      track = (track + 1) % TRACK_COUNT;       // наступне "*" запустить наступний трек
      continue;
    }

    const Note &n = tr.notes[pos++];
    uint32_t ms = 240000UL / (tr.bpm * abs(n.div));
    if (n.div < 0) ms = ms * 3 / 2;            // нота з крапкою
    TickType_t noteEnd = noteStart + pdMS_TO_TICKS(ms);

    uint32_t gapMs = 0;
    if (n.freq != REST) {
      bool repeat = pos < tr.len && tr.notes[pos].freq == n.freq;
      uint32_t pct = repeat ? max<uint32_t>(tr.gapPct, 25) : tr.gapPct;
      gapMs = ms * pct / 100;
      if (repeat && gapMs < 15) gapMs = min<uint32_t>(15, ms / 2);
      if (gapMs > 45) gapMs = 45;
    }
    TickType_t gapTicks = pdMS_TO_TICKS(gapMs);

    buzzerTone(n.freq);
    if (waitUntil(noteEnd - gapTicks)) continue;   // звучання ноти
    if (gapTicks > 0) {
      buzzerTone(REST);                            // короткий відрив
      if (waitUntil(noteEnd)) continue;
    }
    noteStart = noteEnd;
  }
}


void musicReleasePin() { s_released = true; ledcDetach(s_pin); }
void musicAttachPin() {
  ledcAttachChannel(s_pin, 1000, BUZZER_BITS, BUZZER_CHANNEL);
  ledcWrite(s_pin, 0);
  s_released = false;
}

void musicBegin(uint8_t buzzerPin, float duty) {
  s_pin = buzzerPin;
  s_duty = (uint32_t)(duty * ((1UL << BUZZER_BITS) - 1));
  ledcAttachChannel(s_pin, 1000, BUZZER_BITS, BUZZER_CHANNEL);
  ledcWrite(s_pin, 0);
  s_queue = xQueueCreate(6, sizeof(Cmd));
  xTaskCreatePinnedToCore(musicTask, "music", 3072, nullptr, 1, nullptr, 1);
}

const char *musicTrackName(int track) {
  return (track >= 0 && track < TRACK_COUNT) ? TRACKS[track].name : "";
}

int musicTrackCount() { return TRACK_COUNT; }

void musicTracksJson(JsonBuf &j) {
  j.add("\"tracks\":[");
  for (int i = 0; i < TRACK_COUNT; i++) j.add("%s\"%s\"", i ? "," : "", TRACKS[i].name);
  j.add("]");
}

static void post(Op op, int16_t arg = 0) {
  if (!s_queue) return;
  Cmd c{op, arg};
  xQueueSend(s_queue, &c, 0);
}

// Мелодія перебиває багатоголосу пісню (synth.cpp); стоп зупиняє обидві
void musicPlayOrNext() { synthStop(); post(OP_NEXT); }
void musicPrev()       { synthStop(); post(OP_PREV); }
void musicPlay(int track) { synthStop(); post(OP_PLAY, (int16_t)track); }
void musicStop()       { synthStop(); post(OP_STOP); }
void musicSilence()    { post(OP_STOP); }
bool musicHornHeld()   { return (int32_t)(s_hornUntil - millis()) > 0; }

void musicHorn() {
  s_hornUntil = millis() + HORN_HOLD_MS;
  if (!s_hornOn) post(OP_HORN);
}
