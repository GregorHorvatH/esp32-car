"""Мінімальний парсер MIDI: повертає (ticks_per_beat, tempo_changes, notes)
notes: list of (start_tick, end_tick, channel, pitch, velocity, track_index); tempo: [(tick, us_per_beat)]"""
import struct
def vlq(d, i):
    v = 0
    while True:
        b = d[i]; i += 1; v = (v << 7) | (b & 0x7f)
        if not b & 0x80: return v, i
def parse(path):
    d = open(path, 'rb').read()
    assert d[:4] == b'MThd'
    fmt, ntr, tpb = struct.unpack('>HHH', d[8:14])
    i = 8 + struct.unpack('>I', d[4:8])[0]
    tempos, notes, names, progs = [], [], {}, {}
    for t in range(ntr):
        assert d[i:i+4] == b'MTrk', d[i:i+4]
        ln = struct.unpack('>I', d[i+4:i+8])[0]; j = i + 8; end = j + ln; i = end
        tick = 0; status = 0; on = {}
        while j < end:
            dt, j = vlq(d, j); tick += dt
            b = d[j]
            if b == 0xFF:
                typ = d[j+1]; l, j = vlq(d, j+2); data = d[j:j+l]; j += l
                if typ == 0x51: tempos.append((tick, int.from_bytes(data, 'big')))
                elif typ == 0x03: names[t] = data.decode('latin1')
                continue
            if b in (0xF0, 0xF7):
                l, j = vlq(d, j+1); j += l; continue
            if b & 0x80: status = b; j += 1
            ch = status & 0x0f; ev = status & 0xf0
            if ev in (0xC0, 0xD0):
                if ev == 0xC0: progs[(t, ch)] = d[j]
                j += 1; continue
            a, v = d[j], d[j+1]; j += 2
            if ev == 0x90 and v > 0: on[(ch, a)] = (tick, v)
            elif ev == 0x80 or (ev == 0x90 and v == 0):
                if (ch, a) in on:
                    s, vel = on.pop((ch, a)); notes.append((s, tick, ch, a, vel, t))
    return fmt, tpb, sorted(tempos), notes, names, progs
