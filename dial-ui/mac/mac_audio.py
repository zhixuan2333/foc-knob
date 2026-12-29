"""The program that hears what this Mac plays (mac_audio.swift), and the motor's tone correction (motor-eq.json)."""
import json
import math
import pathlib

FOLDER = pathlib.Path(__file__).parent
SOURCE = FOLDER / "mac_audio.swift"
PROGRAM = FOLDER / "__pycache__" / "mac_audio"
EQ = FOLDER / "motor-eq.json"
# [Hz, dB] measured on a table on 2026-12-28; the page measures again for the place where the motor stands
START = [[223, 4], [307, 0], [443, -4], [661, 6], [887, 0], [1109, -7], [1511, -3], [2011, 3], [2609, 3], [3209, -2]]
RATE = 20000


def taps(points, count=481):
    """A filter for 20000 samples a second with these gains; straight lines over log frequency in between."""
    def gain(hz):
        if hz <= points[0][0]:
            return points[0][1]
        for (f0, g0), (f1, g1) in zip(points, points[1:]):
            if hz <= f1:
                return g0 + (g1 - g0) * math.log(hz / f0) / math.log(f1 / f0)
        return points[-1][1]
    steps, half = 1000, count // 2
    size = [10 ** (gain((k + 0.5) * RATE / 2 / steps) / 20) for k in range(steps)]
    return [sum(a * math.cos(math.pi * (k + 0.5) / steps * n) for k, a in enumerate(size)) / steps
            * (0.54 + 0.46 * math.cos(math.pi * n / (half + 1))) for n in range(-half, half + 1)]


def save_eq(points):
    points = [[float(hz), float(db)] for hz, db in points]
    if any(math.isnan(db) for _, db in points):  # before the limits, which would make a number of it
        raise ValueError("points")
    points = [[hz, max(-12.0, min(12.0, db))] for hz, db in points]
    if not 3 <= len(points) <= 60 or not all(100 <= a[0] < b[0] <= 9500 for a, b in zip(points, points[1:])):
        raise ValueError("points")
    EQ.write_text(json.dumps({"rate": RATE, "points": points, "taps": taps(points)}))


def load_eq():
    if not EQ.exists():
        save_eq(START)
    kept = json.loads(EQ.read_text())
    if kept.get("rate") != RATE or len(kept["taps"]) != 481:  # made by an earlier version
        save_eq(kept["points"])
    return EQ.read_bytes()
