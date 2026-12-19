#!/usr/bin/env python3
"""Мелодії машинки (esp32_car/melodies.h) -> esp32_camera/data/melodies.json для сторінки.

Сторінка грає ті самі мелодії й гудок у браузері, щоб той, хто керує здалеку, теж їх «чув».
Порядок треків — як у TRACKS (номер треку з метрик машинки = індекс тут).
Запускається з tools/upload_fs.sh camera; вручну: python3 tools/gen_melodies.py

Формат: {"horn":[f1,f2,swapMs], "tracks":[{"name","bpm","gap","notes":[[freq,div],...]}]}
"""
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "esp32_car" / "melodies.h"
MUSIC = ROOT / "esp32_car" / "music.cpp"
OUT = ROOT / "esp32_camera" / "data" / "melodies.json"

text = re.sub(r"//[^\n]*", "", SRC.read_text(encoding="utf-8"))   # без коментарів

# частоти нот: N_G4 = 392, REST = 0
freq = {m[0]: int(m[1]) for m in re.findall(r"\b(REST|N_[A-G][SB]?\d)\s*=\s*(\d+)", text)}

# масиви нот: const Note NAME[] = { {N_G4, 4}, ... };
arrays = {}
for name, body in re.findall(r"const\s+Note\s+(\w+)\s*\[\]\s*=\s*\{(.*?)\};", text, re.S):
    notes = []
    for note, div in re.findall(r"\{\s*(\w+)\s*,\s*(-?\d+)\s*\}", body):
        if note not in freq:
            raise SystemExit(f"{name}: невідома нота {note}")
        notes.append([freq[note], int(div)])
    arrays[name] = notes

# порядок треків: TRACK("назва", bpm, gapPct, МАСИВ)
table = text[text.index("const Track TRACKS[]"):]
tracks = []
for name, bpm, gap, arr in re.findall(r'TRACK\(\s*"([^"]*)"\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\w+)\s*\)', table):
    if arr not in arrays:
        raise SystemExit(f"{name}: немає масиву {arr}")
    tracks.append({"name": name, "bpm": int(bpm), "gap": int(gap), "notes": arrays[arr]})
if not tracks:
    raise SystemExit("не знайдено жодного треку в TRACKS")

# гудок: HORN_F1, HORN_F2, HORN_SWAP_MS з music.cpp
music = MUSIC.read_text(encoding="utf-8")
horn = [int(re.search(rf"\b{k}\s*=\s*(\d+)", music)[1]) for k in ("HORN_F1", "HORN_F2", "HORN_SWAP_MS")]

OUT.write_text(json.dumps({"horn": horn, "tracks": tracks}, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
print(f"melodies.json: {len(tracks)} треків, {sum(len(t['notes']) for t in tracks)} нот, {OUT.stat().st_size // 1024} КБ")
