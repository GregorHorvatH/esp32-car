#!/usr/bin/env python3
"""MIDI -> esp32_car/song_data.h: багатоголоса пісня для синтезатора машинки (synth.cpp).

Використання: python3 tools/gen_song.py "шлях/до/файлу.mid" "Назва"

Зумер грає 4 тональні голоси й 2 ударні, кожен — одна нота за раз (нова нота перебиває попередню).
Які канали MIDI в який голос іти — VOICES нижче (налаштовано під «You're Only Lonely»: 0 флейта,
1 бас, 4 піано, 6 хор, 9 ударні). Бас піднято на 2 октави: зумер нижче ~200 Гц майже не грає.

Формат події: {dt мс від попередньої, голос | гучність<<4, нота, тривалість мс}
голоси 0..3 — тональні (нота MIDI), 4 — «бочка» (нота — висота удару), 5 — шум (1 малий, 2 хет, 3 тарілка)
"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from midiparse import parse

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "esp32_car" / "song_data.h"

# голос: (канал MIDI, транспонування, яку ноту з акорду брати: "top"/"bottom")
VOICES = [(0, 0, "top"), (1, 24, "bottom"), (4, 0, "top"), (6, 0, "top")]
DRUM_CH = 9
KICK = {35: 40, 36: 40, 41: 52, 43: 55, 45: 59, 47: 62, 48: 64, 50: 67}   # бочка й томи -> висота удару
NOISE = {37: 1, 38: 1, 39: 1, 40: 1, 42: 2, 44: 2, 46: 2, 51: 2, 53: 2, 59: 2, 49: 3, 52: 3, 55: 3, 57: 3}

path, title = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else Path(sys.argv[1]).stem)
fmt, tpb, tempos, notes, _, _ = parse(path)

# такти -> мілісекунди з урахуванням змін темпу
tempos = tempos or [(0, 500000)]
if tempos[0][0] != 0: tempos.insert(0, (0, 500000))
def ms(tick):
    t = 0.0
    for i, (tk, us) in enumerate(tempos):
        nxt = tempos[i + 1][0] if i + 1 < len(tempos) else None
        if nxt is not None and tick > nxt:
            t += (nxt - tk) * us / tpb
        else:
            return (t + (tick - tk) * us / tpb) / 1000.0
    return t / 1000.0

def mono(ns, pick):
    """Одна нота за раз: з одночасних — верхня/нижня, нова перебиває попередню."""
    by = {}
    for n in ns:
        k = n[0]
        if k not in by or (n[3] > by[k][3]) == (pick == "top"): by[k] = n
    out = sorted(by.values())
    res = []
    for i, n in enumerate(out):
        end = n[1]
        if i + 1 < len(out): end = min(end, out[i + 1][0])
        if end > n[0]: res.append((n[0], end, n[3], n[4]))
    return res

events = []   # (start_ms, voice, note, len_ms, vel)
for v, (ch, tr, pick) in enumerate(VOICES):
    for s, e, p, vel in mono([n for n in notes if n[2] == ch], pick):
        events.append((ms(s), v, p + tr, ms(e) - ms(s), vel))
for n in notes:
    if n[2] != DRUM_CH: continue
    if n[3] in KICK: events.append((ms(n[0]), 4, KICK[n[3]], 0, n[4]))
    elif n[3] in NOISE: events.append((ms(n[0]), 5, NOISE[n[3]], 0, n[4]))
events.sort(key=lambda e: (e[0], e[1]))

rows, prev = [], 0
for s, v, p, ln, vel in events:
    t = int(round(s))
    rows.append(f"{{{t - prev},{v | (min(15, vel >> 3) << 4)},{p},{min(65535, int(round(ln)))}}}")
    prev = t
total = int(round(max(e[0] + e[3] for e in events)))

lines = [",".join(rows[i:i + 8]) + "," for i in range(0, len(rows), 8)]
OUT.write_text(
    "// Згенеровано tools/gen_song.py — не редагувати вручну\n#pragma once\n#include <stdint.h>\n\n"
    "struct SongEv { uint16_t dt; uint8_t vv; uint8_t note; uint16_t len; };\n"
    f"static const char SONG_TITLE[] = \"{title}\";\n"
    f"static constexpr uint32_t SONG_MS = {total};\n"
    f"static const SongEv SONG[] = {{\n" + "\n".join(lines) + "\n};\n"
    f"static constexpr uint32_t SONG_LEN = {len(rows)};\n", encoding="utf-8")
print(f"{OUT.name}: {len(rows)} подій, {total/1000:.0f} с, ~{len(rows)*6//1024} КБ")
