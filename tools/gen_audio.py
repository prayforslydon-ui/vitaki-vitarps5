#!/usr/bin/env python3
"""Generates Horizon Launcher's original audio: the menu music loop and the UI sound effects.

Everything is synthesised here from sine/harmonic oscillators, noise and a synthetic reverb, so
the files are original works. Run from the repository root:  python3 tools/gen_audio.py
Outputs: assets/bgm.wav (44.1 kHz stereo) and assets/sfx_*.wav (48 kHz mono), all 16-bit PCM.
"""
import os
import wave

import numpy as np
from scipy.signal import fftconvolve, butter, sosfilt

OUT = os.path.join(os.path.dirname(__file__), "..", "assets")
os.makedirs(OUT, exist_ok=True)
rng = np.random.default_rng(7)


def note_hz(n):  # MIDI note -> Hz
    return 440.0 * 2 ** ((n - 69) / 12)


def write_wav(path, data, sr, channels):
    data = np.clip(data, -1, 1)
    pcm = (data * 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(pcm.tobytes())


def reverb_ir(sr, seconds, decay, seed):
    r = np.random.default_rng(seed)
    n = int(sr * seconds)
    t = np.arange(n) / sr
    ir = r.standard_normal(n) * np.exp(-t * decay)
    sos = butter(2, 5500, "low", fs=sr, output="sos")
    ir = sosfilt(sos, ir)
    ir[: int(0.012 * sr)] *= np.linspace(0, 1, int(0.012 * sr))
    return ir / np.sqrt(np.sum(ir**2))


# ----------------------------------------------------------------------------- music
SR = 44100
BPM = 78
BEAT = 60 / BPM
BAR = 4 * BEAT
# Original progression (MIDI notes): warm major-ninth colours.
CHORDS = [
    [50, 57, 61, 64, 69],  # Dmaj9-ish
    [47, 54, 57, 62, 66],  # Bm11
    [43, 50, 54, 59, 62],  # Gmaj7
    [45, 52, 55, 61, 64],  # A6sus
    [50, 57, 62, 64, 69],  # Dadd9
    [42, 49, 54, 57, 61],  # F#m7
    [43, 50, 55, 59, 66],  # Gmaj9
    [45, 52, 57, 59, 64],  # Asus2
]
LOOP_BARS = len(CHORDS)
LOOP = LOOP_BARS * BAR
LOOP_N = int(round(LOOP * SR))


def pad_voice(freq, n, sr, seed=0):
    r = np.random.default_rng(seed)
    t = np.arange(n) / sr
    out = np.zeros(n)
    for detune in (-0.12, 0.0, 0.13):
        f = freq * 2 ** (detune / 12)
        ph = r.uniform(0, 2 * np.pi)
        for h in range(1, 7):
            out += np.sin(2 * np.pi * f * h * t + ph * h) / (h**1.8)
    env = np.minimum(1, t / 1.4) * np.minimum(1, (t[-1] - t) / 1.2 + 0.0001)
    return out * env


def bell(freq, n, sr, decay=2.6):
    t = np.arange(n) / sr
    mod = np.sin(2 * np.pi * freq * 3.5 * t) * np.exp(-t * 6) * 1.2
    tone = np.sin(2 * np.pi * freq * t + mod) + 0.25 * np.sin(2 * np.pi * freq * 2 * t)
    env = np.exp(-t * decay) * np.minimum(1, t / 0.004)
    return tone * env


def render_music():
    reps = 3  # render 3 loops, keep the middle one so the reverb tail wraps seamlessly
    total = LOOP_N * reps + SR * 4
    L = np.zeros(total)
    R = np.zeros(total)
    for rep in range(reps):
        for b, chord in enumerate(CHORDS):
            start = int(round((rep * LOOP + b * BAR) * SR))
            n = int(round(BAR * 1.35 * SR))
            # pad (overlaps into the next bar for a smooth crossfade)
            for i, nn in enumerate(chord[1:]):
                v = pad_voice(note_hz(nn), n, SR, seed=b * 10 + i) * 0.045
                pan = 0.3 + 0.4 * (i / 3)
                L[start : start + n] += v * (1 - pan)
                R[start : start + n] += v * pan
            # sub bass
            t = np.arange(n) / SR
            bass = np.sin(2 * np.pi * note_hz(chord[0] - 12) * t) * 0.16
            bass *= np.minimum(1, t / 0.3) * np.exp(-t * 0.35)
            L[start : start + n] += bass
            R[start : start + n] += bass
            # bell arpeggio on eighth notes, gentle pattern
            pattern = [4, 2, 3, 1, 4, 3, 2, 3]
            for k, idx in enumerate(pattern):
                if (b + k) % 5 == 3:
                    continue
                s = start + int(round(k * BEAT / 2 * SR))
                m = int(SR * 2.4)
                vel = 0.07 + 0.03 * ((k * 7 + b * 3) % 4) / 3
                v = bell(note_hz(chord[idx] + 12), m, SR) * vel
                pan = 0.25 if k % 2 == 0 else 0.75
                L[s : s + m] += v * (1 - pan)
                R[s : s + m] += v * pan
            # high shimmer every other bar
            if b % 2 == 1:
                s = start + int(round(2.5 * BEAT * SR))
                m = int(SR * 3.0)
                v = bell(note_hz(chord[-1] + 24), m, SR, decay=1.6) * 0.025
                L[s : s + m] += v * 0.4
                R[s : s + m] += v * 0.6
    irl = reverb_ir(SR, 3.2, 1.9, 1)
    irr = reverb_ir(SR, 3.2, 1.9, 2)
    wet_l = fftconvolve(L, irl)[:total]
    wet_r = fftconvolve(R, irr)[:total]
    L2 = L * 0.62 + wet_l * 0.55
    R2 = R * 0.62 + wet_r * 0.55
    a, b = LOOP_N, 2 * LOOP_N
    stereo = np.stack([L2[a:b], R2[a:b]], axis=1)
    stereo = np.tanh(stereo * 1.4) / np.tanh(1.4)
    stereo *= 0.72 / np.max(np.abs(stereo))
    write_wav(os.path.join(OUT, "bgm.wav"), stereo.reshape(-1), SR, 2)


# ----------------------------------------------------------------------------- effects
FS = 48000


def env_exp(n, decay, attack=0.002):
    t = np.arange(n) / FS
    return np.exp(-t * decay) * np.minimum(1, t / attack)


def tone(freq, dur, decay, harm=0.2):
    n = int(FS * dur)
    t = np.arange(n) / FS
    return (np.sin(2 * np.pi * freq * t) + harm * np.sin(2 * np.pi * freq * 2 * t)) * env_exp(n, decay)


def place(buf, sig, at):
    s = int(at * FS)
    buf[s : s + len(sig)] += sig[: len(buf) - s]


def finish(sig, gain):
    sig = sig / (np.max(np.abs(sig)) + 1e-9) * gain
    fade = int(0.004 * FS)
    sig[-fade:] *= np.linspace(1, 0, fade)
    return sig


def small_reverb(sig, amount=0.25):
    ir = reverb_ir(FS, 0.9, 5.0, 3)
    wet = fftconvolve(sig, ir)[: len(sig)]
    return sig + wet * amount


def sfx():
    out = {}
    # navigation tick
    s = np.zeros(int(0.05 * FS))
    place(s, tone(2350, 0.05, 90, 0.1), 0)
    place(s, 0.3 * tone(4700, 0.03, 140, 0), 0)
    out["nav"] = finish(s, 0.35)
    # category change: soft whoosh + tone
    n = int(0.26 * FS)
    noise = rng.standard_normal(n)
    sos = butter(2, [700, 3200], "band", fs=FS, output="sos")
    wh = sosfilt(sos, noise) * np.sin(np.linspace(0, np.pi, n)) ** 2
    buf = np.zeros(int(0.3 * FS))
    place(buf, wh * 0.6, 0)
    place(buf, tone(note_hz(81), 0.2, 18), 0.05)
    out["tab"] = finish(buf, 0.4)
    # confirm chime
    buf = np.zeros(int(0.6 * FS))
    place(buf, tone(note_hz(88), 0.5, 9), 0)
    place(buf, tone(note_hz(95), 0.5, 8), 0.07)
    out["confirm"] = finish(small_reverb(buf), 0.5)
    # back
    buf = np.zeros(int(0.35 * FS))
    place(buf, tone(note_hz(84), 0.25, 16), 0)
    place(buf, tone(note_hz(79), 0.25, 14), 0.06)
    out["back"] = finish(buf, 0.38)
    # favorite
    buf = np.zeros(int(0.5 * FS))
    for i, nn in enumerate([84, 88, 91, 96]):
        place(buf, tone(note_hz(nn), 0.25, 15), i * 0.045)
    out["fav"] = finish(small_reverb(buf), 0.45)
    # settings open
    buf = np.zeros(int(0.3 * FS))
    place(buf, tone(note_hz(76), 0.25, 14, 0.4), 0)
    place(buf, tone(note_hz(83), 0.2, 16), 0.03)
    out["open"] = finish(buf, 0.4)
    # launch: rising swell into a bright chord
    dur = 1.6
    n = int(dur * FS)
    t = np.arange(n) / FS
    sweep = np.sin(2 * np.pi * np.cumsum(np.linspace(220, 880, n)) / FS) * np.minimum(1, t / 0.6) * np.exp(-np.maximum(0, t - 0.6) * 4)
    buf = np.zeros(n)
    place(buf, sweep * 0.35, 0)
    for nn in (74, 78, 81, 86, 90):
        place(buf, tone(note_hz(nn), 1.0, 3.2), 0.55)
    out["launch"] = finish(small_reverb(buf, 0.4), 0.6)
    # startup
    dur = 2.6
    n = int(dur * FS)
    t = np.arange(n) / FS
    buf = np.zeros(n)
    for nn in (50, 57, 62, 66, 69):
        f = note_hz(nn)
        sw = (np.sin(2 * np.pi * f * t) + 0.3 * np.sin(2 * np.pi * f * 2 * t)) * np.minimum(1, t / 0.9) * np.exp(-np.maximum(0, t - 0.9) * 1.6)
        buf += sw * 0.2
    for i, nn in enumerate((86, 90, 93, 98)):
        place(buf, tone(note_hz(nn), 1.2, 3.5) * 0.35, 0.75 + i * 0.09)
    out["startup"] = finish(small_reverb(buf, 0.5), 0.6)
    for name, sig in out.items():
        write_wav(os.path.join(OUT, f"sfx_{name}.wav"), sig, FS, 1)


if __name__ == "__main__":
    render_music()
    sfx()
    for f in sorted(os.listdir(OUT)):
        print(f, os.path.getsize(os.path.join(OUT, f)))
