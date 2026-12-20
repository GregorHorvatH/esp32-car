#include "remote.h"
#include "config.h"
#include "controls.h"
#include "telemetry.h"
#include "music.h"
#include "speech.h"
#include "synth.h"
#include "pcm_out.h"
#include "gamepad.h"
#include "safety.h"
#include <esp_app_desc.h>
#include <esp_ota_ops.h>

void remoteCommand(const char *cmd) {
  switch (cmd[0]) {
    case 'D': {
      int y = 0, x = 0, r = 0;
      if (sscanf(cmd + 1, "%d %d %d", &y, &x, &r) == 3)
        driveCommand(mixDrive(constrain(y, -255, 255), constrain(x, -255, 255), constrain(r, -255, 255)));
      break;
    }
    case 'S': {                                   // "S 1" / "S -1" — крок вгору/вниз, "S =кут" — плавно на кут 0..180
      const char *a = cmd + 1;
      while (*a == ' ') a++;
      if (*a == '=') servoGoto(atoi(a + 1));
      else servoNudge(atoi(a) > 0 ? +1 : -1);
      break;
    }
    case 'C': servoCenter(); break;
    case 'M': {                                   // "M" далі, "M p" назад, "M n" трек n, "M s" пісня
      const char *a = cmd + 1;
      while (*a == ' ') a++;
      if (*a == 's') {                            // "M s" — пісня: грати/зупинити; "+ [n]" грати (пісню n), "-" стоп,
        const char *b = a + 1;                    //  ">" наступна, "<" попередня
        while (*b == ' ') b++;
        if (*b == '+') { b++; while (*b == ' ') b++; synthPlay(*b ? atoi(b) : -1); }
        else if (*b == '-') synthStop();
        else if (*b == '>') synthNext();
        else if (*b == '<') synthPrev();
        else synthToggle();
      }
      else if (*a == 'm') synthMute(atoi(a + 1));   // "M m маска" — вимкнути канали пісні
      else if (!*a) musicPlayOrNext();
      else if (*a == 'p') musicPrev();
      else musicPlay(atoi(a));
      break;
    }
    case 'B': musicHorn(); break;                 // гудок — повторювати, доки тримають
    case 'X': musicStop(); break;
    case 'T':                                     // "T текст" — сказати (англійською, SAM)
      if (cmd[1] == 'V') {                        // "TV швидкість висота горло рот підсилення" — голос
        int v[5];
        if (sscanf(cmd + 2, "%d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4]) == 5)
          speechSetVoice({ (uint8_t)v[0], (uint8_t)v[1], (uint8_t)v[2], (uint8_t)v[3], (uint8_t)v[4] });
      } else speechSay(cmd + 1);
      break;
    case 'G': {                                   // "G w 0|1" віртуальна стіна, "G b 0|1" гальмо
      char what = 0; int on = 0;
      if (sscanf(cmd + 1, " %c %d", &what, &on) == 2) {
        if (what == 'w') safetySetWall(on);
        else if (what == 'b') safetySetBrake(on);
      }
      break;
    }
  }
}

void remoteFastJson(JsonBuf &j) {
  uint32_t now = millis();
  j.add("\"motor\":[%d,%d,%d,%d]", telemetry.motor[0], telemetry.motor[1],
        telemetry.motor[2], telemetry.motor[3]);
  j.add(",\"servo\":%d", telemetry.servoAngle);
  int tr = telemetry.musicTrack;
  j.add(",\"music\":{\"track\":%d,\"name\":\"%s\",\"n\":%d,\"horn\":%u}", tr, tr >= 0 ? musicTrackName(tr) : "",
        musicTrackCount(), telemetry.horn);
  int sg = synthSong();
  j.add(",\"song\":{\"on\":%d,\"i\":%d,\"n\":%d,\"pos\":%lu,\"len\":%lu,\"mute\":%u,\"why\":%u,\"name\":\"%s\"}",
        synthPlaying(), sg, synthSongCount(), (unsigned long)synthPosMs(), (unsigned long)synthLenMs(sg),
        synthMuted(), synthStopReason(), synthTitle(sg));
  SafetyState s = safetyState();
  // датчики — лише ввімкнені (лінія — для віртуальної стіни, ультразвук — для гальма)
  if (s.wall) j.add(",\"line\":[%u,%u,%u]", telemetry.line[0], telemetry.line[1], telemetry.line[2]);
  if (s.brake) j.add(",\"us\":%u", telemetry.usMm);
  j.add(",\"safe\":{\"wall\":%d,\"brake\":%d,\"on\":%d,\"tape\":%d,\"block\":%d,\"bp\":%u}",
        s.wall, s.brake, s.onLine, s.tape, s.block, s.brakePct);
  if (SAFETY_LOG) {
    static char slog[720];
    safetyLogJson(slog, sizeof(slog), now);
    if (slog[0]) j.add(",\"slog\":%s", slog);
  }
  uint32_t irMs = telemetry.irMs;
  j.add(",\"ir\":{\"key\":%u,\"ago\":%ld}", telemetry.irKey, irMs ? (long)(now - irMs) : -1L);
#if ENABLE_PS3
  GamepadState g = gamepadState();
  j.add(",\"ps3\":{\"on\":%d,\"bat\":%u,\"lx\":%d,\"ly\":%d,\"rx\":%d,\"ry\":%d}",
        g.connected, g.battery, g.lx, g.ly, g.rx, g.ry);
#endif
}

// Завантаження CPU — приріст часу роботи кожної задачі між двома викликами
static constexpr int MAX_TASKS = 40;
static TaskStatus_t s_tasks[MAX_TASKS];
static struct { TaskHandle_t h; configRUN_TIME_COUNTER_TYPE rt; } s_prev[MAX_TASKS];
static int s_prevN = 0;
static configRUN_TIME_COUNTER_TYPE s_prevTotal = 0;

void remoteSystemJson(JsonBuf &j) {
  static char fw[9] = "";
  if (!fw[0]) esp_app_get_elf_sha256(fw, sizeof(fw));     // відбиток прошивки: змінюється з кожною збіркою
  const esp_partition_t *run = esp_ota_get_running_partition();   // слот, з якого запущена (app0/app1) 
  j.add("\"up\":%lu,\"fw\":\"%s\",\"slot\":\"%s\"", (unsigned long)millis(), fw, run ? run->label : "?");
  j.add(",\"songs\":[");
  for (int i = 0; i < synthSongCount(); i++) j.add("%s\"%s\"", i ? "," : "", synthTitle(i));
  j.add("]");
  const SpeechVoice &sv = speechVoice();
  j.add(",\"voice\":[%u,%u,%u,%u,%u]", sv.speed, sv.pitch, sv.throat, sv.mouth, sv.gain);
  j.add(",\"rst\":%d", (int)esp_reset_reason());   // чому перезапускалась (esp_reset_reason_t): 9 — просіло живлення
  j.add(",\"heap\":{\"free\":%u,\"min\":%u,\"blk\":%u}", (unsigned)ESP.getFreeHeap(),
        (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap());

  configRUN_TIME_COUNTER_TYPE total = 0;
  UBaseType_t n = uxTaskGetSystemState(s_tasks, MAX_TASKS, &total);
  configRUN_TIME_COUNTER_TYPE dTotal = total - s_prevTotal;
  auto pct = [&](const TaskStatus_t &t) -> int {
    for (int i = 0; i < s_prevN; i++)
      if (s_prev[i].h == t.xHandle && dTotal)
        return (int)((uint64_t)(t.ulRunTimeCounter - s_prev[i].rt) * 1000 / dTotal);   // ‰
    return 0;
  };

  TaskHandle_t idle0 = xTaskGetIdleTaskHandleForCore(0);
  TaskHandle_t idle1 = xTaskGetIdleTaskHandleForCore(1);
  int cpu[2] = {0, 0};
  j.add(",\"tasks\":[");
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
    // [назва, ядро (-1 = будь-яке), пріоритет, вільно стеку (байт), CPU (‰ одного ядра)]
    j.add("%s[\"%s\",%d,%u,%u,%d]", i ? "," : "", t.pcTaskName, core,
          (unsigned)t.uxCurrentPriority, (unsigned)t.usStackHighWaterMark, p);
  }
  j.add("],\"cpu\":[%d,%d]", max(cpu[0], 0), max(cpu[1], 0));

  s_prevN = min((int)n, MAX_TASKS);
  for (int i = 0; i < s_prevN; i++) { s_prev[i].h = s_tasks[i].xHandle; s_prev[i].rt = s_tasks[i].ulRunTimeCounter; }
  s_prevTotal = total;
}
