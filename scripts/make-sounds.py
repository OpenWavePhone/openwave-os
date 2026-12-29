#!/usr/bin/env python3
"""Make the sounds of OpenWave's interface.

They are written here note by note, so nothing is sampled from anywhere else. Run this after
changing one; the WAV files it writes are kept in the Ocean repository.
"""
from array import array
from pathlib import Path
import argparse
import math
import random
import sys
import wave

RATE = 48000
ROOT = Path(__file__).resolve().parents[1]
NOTES = {'C': 0, 'C#': 1, 'D': 2, 'D#': 3, 'E': 4, 'F': 5, 'F#': 6, 'G': 7, 'G#': 8, 'A': 9, 'A#': 10, 'B': 11}

# (times the note's pitch, loudness, how fast it dies away)
WOOD = ((1, 1.0, 1.0), (3.93, 0.32, 3.4), (9.2, 0.07, 6.0))
SOFT = ((1, 1.0, 1.0), (2, 0.18, 1.4))


def pitch(name):
    return 440 * 2 ** ((NOTES[name[:-1]] + 12 * (int(name[-1]) - 4) - 9) / 12)


def tone(track, start, frequency, seconds, loudness, voice):
    """Strike one note."""
    first = int(start * RATE)
    count = min(int(seconds * RATE), len(track) - first)
    for multiple, share, speed in voice:
        phase = 0.0
        for i in range(count):
            t = i / RATE
            phase += 2 * math.pi * frequency * multiple / RATE
            attack = min(1.0, t / 0.004)
            fade = min(1.0, (count - i) / (0.01 * RATE))
            track[first + i] += loudness * share * attack * fade * math.exp(-t * speed * 5 / seconds) * math.sin(phase)


def click(track, start, seconds, loudness, seed):
    noise = random.Random(seed)
    first, last = int(start * RATE), 0.0
    for i in range(int(seconds * RATE)):
        last += 0.45 * (noise.uniform(-1, 1) - last)
        track[first + i] += loudness * last * math.exp(-i / RATE * 6 / seconds)


def silence(seconds):
    return [0.0] * int(seconds * RATE)


def lock():
    track = silence(0.2)
    click(track, 0, 0.03, 0.8, 1)
    tone(track, 0.02, pitch('E5'), 0.14, 0.5, WOOD)
    return track


def unlock():
    track = silence(0.26)
    tone(track, 0, pitch('E5'), 0.13, 0.45, WOOD)
    tone(track, 0.07, pitch('B5'), 0.18, 0.5, WOOD)
    return track


def screenshot():
    track = silence(0.24)
    click(track, 0, 0.05, 1.0, 2)
    click(track, 0.09, 0.11, 0.8, 3)
    return track


def volume():
    track = silence(0.09)
    tone(track, 0, pitch('A5'), 0.08, 0.5, SOFT)
    return track


# How loud the highest peak is, out of 1
SOUNDS = {'lock': (lock, 0.3), 'unlock': (unlock, 0.3), 'screenshot': (screenshot, 0.35), 'volume': (volume, 0.25)}


def write(path, track, loudness):
    scale = loudness * 32767 / max(abs(value) for value in track)
    samples = array('h', (round(value * scale) for value in track))
    if sys.byteorder == 'big':
        samples.byteswap()
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), 'wb') as output:
        output.setnchannels(1)
        output.setsampwidth(2)
        output.setframerate(RATE)
        output.writeframes(samples.tobytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--output', type=Path, default=ROOT / 'OceanLauncher/OceanLauncher/sounds/ui')
    options = parser.parse_args()
    for name, (make, loudness) in SOUNDS.items():
        write(options.output / f'{name}.wav', make(), loudness)
        print(options.output / f'{name}.wav')


if __name__ == '__main__':
    main()
