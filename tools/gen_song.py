#!/usr/bin/env python3
"""Плейліст багатоголосих пісень для синтезатора машинки (synth.cpp): MIDI -> esp32_car/song_data.h.

Пісні перелічено в tools/songs.json: [{"file": "шлях.mid", "title": "Назва", "voices": "..."}, ...]
  voices — 4 голоси по черзі (мелодія, бас, акомпанемент 1 і 2): "канал:транспонування:top|bottom,...",
  напр. "0:0:top,3:12:bottom,1:0:top,1:0:bottom". top/bottom — яку ноту брати з акорду.
  Кілька каналів в один голос — через «/» ("4/13:12:top"), канал без нот — голос мовчить.
  Бас зазвичай піднімають на 1–2 октави (12/24): зумер нижче ~200 Гц майже не грає.

Зібрати плейліст:     python3 tools/gen_song.py
Подивитись канали:    python3 tools/gen_song.py "файл.mid" --channels

Кожен голос грає одну ноту за раз (нова перебиває попередню). Ударні (канал 9) — «бочка» й шум.
Формат події: {dt мс від попередньої, голос | гучність<<4, нота, тривалість мс}
голоси 0..3 — тональні (нота MIDI), 4 — «бочка» (нота — висота удару), 5 — шум (1 малий, 2 хет, 3 тарілка)
"""
import json
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from midiparse import parse

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "esp32_car" / "song_data.h"
LIST = ROOT / "tools" / "songs.json"

DRUM_CH = 9
KICK = {35: 40, 36: 40, 41: 52, 43: 55, 45: 59, 47: 62, 48: 64, 50: 67,   # бочка й томи -> висота удару
        60: 72, 61: 69, 62: 74, 63: 72, 64: 67}                            # бонго й конги — високі «томи»
NOISE = {37: 1, 38: 1, 39: 1, 40: 1, 42: 2, 44: 2, 46: 2, 51: 2, 53: 2, 54: 2, 59: 2,
         49: 3, 52: 3, 55: 3, 57: 3}                                       # 1 малий, 2 хет/тамбурин, 3 тарілка


def channels(path):
    _, _, _, notes, names, progs = parse(path)
    for ch in sorted({n[2] for n in notes}):
        ns = [n for n in notes if n[2] == ch]
        ps = [n[3] for n in ns]
        ev = sorted([(n[0], 1) for n in ns] + [(n[1], -1) for n in ns]); c = m = 0
        for _, x in ev: c += x; m = max(m, c)
        trk = sorted({n[5] for n in ns})
        print(f"канал {ch:2}: {', '.join(names.get(t, '') for t in trk) or '-'}, програма {progs.get((trk[0], ch))}, "
              f"нот {len(ns)}, висота {min(ps)}..{max(ps)}, до {m} одночасно")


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


def song(path, voices):
    _, tpb, tempos, notes, _, _ = parse(path)
    tempos = tempos or [(0, 500000)]
    if tempos[0][0] != 0: tempos.insert(0, (0, 500000))

    def ms(tick):                                  # такти -> мілісекунди з урахуванням змін темпу
        t = 0.0
        for i, (tk, us) in enumerate(tempos):
            nxt = tempos[i + 1][0] if i + 1 < len(tempos) else None
            if nxt is not None and tick > nxt:
                t += (nxt - tk) * us / tpb
            else:
                return (t + (tick - tk) * us / tpb) / 1000.0
        return t / 1000.0

    events = []   # (start_ms, voice, note, len_ms, vel)
    for v, (ch, tr, pick) in enumerate(voices):
        for s, e, p, vel in mono([n for n in notes if n[2] in ch], pick):
            events.append((ms(s), v, p + tr, ms(e) - ms(s), vel))
    for n in notes:
        if n[2] != DRUM_CH: continue
        if n[3] in KICK: events.append((ms(n[0]), 4, KICK[n[3]], 0, n[4]))
        elif n[3] in NOISE: events.append((ms(n[0]), 5, NOISE[n[3]], 0, n[4]))
    events.sort(key=lambda e: (e[0], e[1]))
    start = int(events[0][0])                      # без тиші на початку
    rows, prev = [], start
    for s, v, p, ln, vel in events:
        t = int(round(s))
        rows.append(f"{{{t - prev},{v | (min(15, vel >> 3) << 4)},{p},{min(65535, int(round(ln)))}}}")
        prev = t
    total = int(round(max(e[0] + e[3] for e in events))) - start
    return rows, total


def parse_voices(text):
    vs = [({int(x) for x in c.split("/")}, int(t), p) for c, t, p in (v.split(":") for v in text.split(","))]
    if len(vs) != 4 or any(p not in ("top", "bottom") for _, _, p in vs):
        raise SystemExit(f"voices «{text}»: потрібно 4 голоси канал:транспонування:top|bottom")
    return vs


if len(sys.argv) > 2 and sys.argv[2] == "--channels":
    channels(sys.argv[1])
    sys.exit(0)

songs = json.loads(LIST.read_text(encoding="utf-8"))
out = ["// Згенеровано tools/gen_song.py з tools/songs.json — не редагувати вручну", "#pragma once",
       "#include <stdint.h>", "",
       "struct SongEv { uint16_t dt; uint8_t vv; uint8_t note; uint16_t len; };",
       "struct Song { const char *title; uint32_t ms; const SongEv *ev; uint32_t len; };", ""]
table = []
for i, sg in enumerate(songs):
    path = Path(sg["file"]).expanduser()
    rows, total = song(path, parse_voices(sg["voices"]))
    title = sg["title"].replace("\\", "").replace('"', "'")
    out.append(f"// {title}: {path.name}")
    out.append(f"static const SongEv SONG{i}[] = {{")
    out += ["  " + ",".join(rows[k:k + 8]) + "," for k in range(0, len(rows), 8)]
    out.append("};")
    table.append(f'  {{ "{title}", {total}, SONG{i}, {len(rows)} }},')
    print(f"{i + 1}. {title}: {len(rows)} подій, {total / 1000:.0f} с, ~{len(rows) * 6 // 1024} КБ")
out += ["", "static const Song SONGS[] = {"] + table + ["};",
        "static constexpr int SONG_COUNT = sizeof(SONGS) / sizeof(SONGS[0]);", ""]
OUT.write_text("\n".join(out), encoding="utf-8")
print(f"{OUT.name}: {len(songs)} пісень")
