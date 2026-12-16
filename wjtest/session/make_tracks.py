#!/usr/bin/env python3
"""The test music for CaptionFX's checks: three tagged 30-second tracks, made here, nothing
downloaded or licensed. Standard library only, so it runs in every guest (Windows too).

    track1.wav  a kick every 0.5 s (beat detection), with a quiet hi-hat between
    track2.wav  a bass sweep 40 -> 320 Hz and back, slightly square for harmonics
    track3.wav  broadband: pink noise with a slow tremolo, plus a chord

WAV with RIFF INFO tags (title, artist, album): mpv publishes them over MPRIS, and the
checks look for "Track <n>" or "wjtest" in the song title. Windows' player sets the same
titles itself.

    python3 make_tracks.py <output dir>
"""

from __future__ import annotations

import math
import os
import random
import struct
import sys
from array import array

RATE = 44100
SECONDS = 30
ARTIST = "CaptionFX wjtest"
ALBUM = "wjtest"


def fade(n: int, i: int, fin: int, fout: int) -> float:
    """Linear fade-in over fin samples and fade-out over the last fout samples of n."""
    g = 1.0
    if fin and i < fin:
        g = i / fin
    if fout and i >= n - fout:
        g = min(g, (n - i) / fout)
    return g


def track1(rng: random.Random) -> list[float]:
    """A kick (a sine falling 150 -> 45 Hz) on every half second, a hi-hat on the off-beat."""
    beat = [0.0] * (RATE // 2)
    n = int(0.15 * RATE)
    phase = 0.0
    for i in range(n):
        f = 150 * (45 / 150) ** (i / n)               # exponential fall
        phase += 2 * math.pi * f / RATE
        beat[i] += math.sin(phase) * fade(n, i, int(0.002 * RATE), int(0.12 * RATE))
    n = int(0.04 * RATE)
    start = int(0.25 * RATE)
    prev = 0.0
    for i in range(n):
        x = rng.uniform(-1, 1)
        hp, prev = x - prev, x                        # a first-difference high-pass: the hiss
        beat[start + i] += 0.25 * 0.5 * hp * fade(n, i, int(0.001 * RATE), int(0.03 * RATE))
    return beat * (SECONDS * 2)


def track2(rng: random.Random) -> list[float]:
    """A bass sweep up for 15 s (exponential, 40 -> 320 Hz), then the same backwards."""
    n = RATE * SECONDS // 2
    up = [0.0] * n
    phase = 0.0
    for i in range(n):
        f = 40 * 8 ** (i / n)
        phase += 2 * math.pi * f / RATE
        s = math.sin(phase)
        amod = 0.7 + 0.3 * (1 if math.sin(math.pi * i / RATE) >= 0 else -1)   # a 0.5 Hz square swell
        up[i] = (0.75 * s + 0.25 * (1 if s >= 0 else -1)) * amod * 0.8
    return up + up[::-1]


def track3(rng: random.Random) -> list[float]:
    """Pink noise (Paul Kellet's filter) with a 0.5 Hz tremolo, plus an A major chord."""
    n = RATE * SECONDS
    out = [0.0] * n
    b0 = b1 = b2 = b3 = b4 = b5 = b6 = 0.0
    w = [2 * math.pi * f / RATE for f in (220, 277, 330)]
    for i in range(n):
        x = rng.uniform(-1, 1)
        b0 = 0.99886 * b0 + x * 0.0555179
        b1 = 0.99332 * b1 + x * 0.0750759
        b2 = 0.96900 * b2 + x * 0.1538520
        b3 = 0.86650 * b3 + x * 0.3104856
        b4 = 0.55000 * b4 + x * 0.5329522
        b5 = -0.7616 * b5 - x * 0.0168980
        pink = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + x * 0.5362) * 0.11
        b6 = x * 0.115926
        trem = 1 - 0.7 * (0.5 + 0.5 * math.sin(2 * math.pi * 0.5 * i / RATE))
        chord = sum(math.sin(k * i) for k in w)
        out[i] = 0.6 * pink * trem + 0.2 * chord
    return out


def normalize(x: list[float], db: float = -3.0) -> list[float]:
    peak = max(1e-9, max(abs(v) for v in x))
    g = 10 ** (db / 20) / peak
    return [v * g for v in x]


def info_chunk(tags: dict[str, str]) -> bytes:
    body = b"INFO"
    for key, text in tags.items():
        data = text.encode("utf-8") + b"\0"
        if len(data) % 2:
            data += b"\0"
        body += key.encode() + struct.pack("<I", len(data)) + data
    return b"LIST" + struct.pack("<I", len(body)) + body


def write_wav(path: str, mono: list[float], title: str) -> None:
    pcm = array("h", (max(-32767, min(32767, int(v * 32767))) for v in mono for _ in range(2)))  # stereo
    if sys.byteorder != "little":
        pcm.byteswap()
    data = pcm.tobytes()
    fmt = struct.pack("<HHIIHH", 1, 2, RATE, RATE * 4, 4, 16)
    info = info_chunk({"INAM": title, "IART": ARTIST, "IPRD": ALBUM})
    chunks = b"fmt " + struct.pack("<I", len(fmt)) + fmt + info + b"data" + struct.pack("<I", len(data)) + data
    tmp = path + ".part"
    with open(tmp, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 4 + len(chunks)) + b"WAVE" + chunks)
    os.replace(tmp, path)


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__.strip().splitlines()[-1].strip(), file=sys.stderr)
        return 2
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for n, make in enumerate((track1, track2, track3), 1):
        title = f"wjtest – Track {n}"
        write_wav(os.path.join(out, f"track{n}.wav"), normalize(make(random.Random(n))), title)
        print(f"track{n}.wav  {SECONDS}s  {title}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
