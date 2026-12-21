# SPDX-License-Identifier: Apache-2.0
"""Writes the synthetic voice takes the dialogue test uses
(demo/tests/fixtures/dialogue/<lang>/*.wav): a glottal pulse train through
three formant resonators, one vowel per syllable, with a syllable envelope.
No recordings, so the files are ours (CC0). Deterministic.

Usage: python tools/make_dialogue_fixtures.py
"""
import math
import os
import struct
import wave

RATE = 48000
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "demo", "tests", "fixtures", "dialogue")

# Formants (Hz) of a few vowels.
VOWELS = {
    "a": (730, 1090, 2440),
    "e": (530, 1840, 2480),
    "i": (270, 2290, 3010),
    "o": (570, 840, 2410),
    "u": (300, 870, 2240),
}


class Resonator:
    def __init__(self):
        self.y1 = 0.0
        self.y2 = 0.0

    def run(self, x, freq, bw):
        r = math.exp(-math.pi * bw / RATE)
        a1 = 2.0 * r * math.cos(2.0 * math.pi * freq / RATE)
        a2 = -r * r
        y = (1.0 - r) * x + a1 * self.y1 + a2 * self.y2
        self.y2 = self.y1
        self.y1 = y
        return y


def take(vowels, pitch, seconds, level=0.35):
    n = int(seconds * RATE)
    out = [0.0] * n
    res = [Resonator(), Resonator(), Resonator()]
    phase = 0.0
    syll = len(vowels)
    lead = int(0.05 * RATE)
    body = n - 2 * lead
    for i in range(n):
        t = i / RATE
        f0 = pitch * (1.0 + 0.03 * math.sin(2.0 * math.pi * 5.0 * t)) * (1.0 - 0.15 * i / n)
        phase += f0 / RATE
        pulse = 0.0
        if phase >= 1.0:
            phase -= 1.0
            pulse = 1.0
        k = min(syll - 1, max(0, (i - lead) * syll // max(1, body)))
        pos = ((i - lead) * syll / max(1, body)) - k
        env = 0.0
        if lead <= i < n - lead:
            env = math.sin(math.pi * min(1.0, max(0.0, pos))) ** 0.6
        f = VOWELS[vowels[k]]
        y = 0.0
        for j in range(3):
            y += res[j].run(pulse, f[j], 80.0 + 40.0 * j) * (1.0, 0.6, 0.3)[j]
        out[i] = y * env
    peak = max(abs(v) for v in out) or 1.0
    return [v / peak * level for v in out]


def write(path, samples):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", max(-32767, min(32767, int(round(v * 32767))))) for v in samples))


TAKES = {
    "en/guard_042.wav": ("aeio", 120.0, 1.2),
    "fr/guard_042.wav": ("eaoi", 125.0, 1.4),
    "de/guard_042.wav": ("aiueoa", 118.0, 2.0),
    "en/guard_043.wav": ("oai", 115.0, 0.9),
    "en/player_001.wav": ("ie", 190.0, 0.8),
}

if __name__ == "__main__":
    for name, (vowels, pitch, seconds) in TAKES.items():
        write(os.path.join(ROOT, name), take(vowels, pitch, seconds))
        print("wrote", name)
