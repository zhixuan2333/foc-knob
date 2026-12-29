"""Sends what this Mac plays to the motor, and keeps the motor's tone correction (motor-eq.json)."""
import array
import json
import math
import pathlib
import subprocess
import threading
import time

FOLDER = pathlib.Path(__file__).parent
SOURCE = FOLDER / "mac_audio.swift"
PROGRAM = FOLDER / "__pycache__" / "mac_audio"
EQ = FOLDER / "motor-eq.json"
# [Hz, dB] measured on a table on 2026-12-28; the page measures again for the place where the motor stands
START = [[223, 4], [307, 0], [443, -4], [661, 6], [887, 0], [1109, -7], [1511, -3], [2011, 3], [2609, 3], [3209, -2]]
KNOB = 3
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


class MacAudio:
    def __init__(self, send, publish, wave, dial):
        self.send, self.publish, self.wave, self.dial = send, publish, wave, dial
        self.process = None
        self.lock = threading.Lock()
        self.began = 0.0
        self.mute, self.clean, self.count = True, False, 0
        self.error = ""

    @property
    def on(self):
        return self.process is not None

    def news(self):
        return {"on": self.on, "mute": self.mute, "clean": self.clean, "volume": self.wave.volume,
                "knob": self.dial.motor, "error": self.error}

    def tell(self):
        self.publish("mac", self.news())

    def start(self, mute, clean, knob, running):
        """`knob`: the dial becomes its volume knob. `running`: the dial is on already."""
        self.stop()
        self.mute, self.clean, self.error = mute, clean, ""
        try:
            if not PROGRAM.exists() or PROGRAM.stat().st_mtime < SOURCE.stat().st_mtime:
                PROGRAM.parent.mkdir(exist_ok=True)
                subprocess.run(["swiftc", "-O", "-o", str(PROGRAM), str(SOURCE)], check=True, capture_output=True, timeout=120)
            load_eq()
            with self.lock:
                self.wave.clear()
                if knob:
                    self.dial.take(running)
                elif not running:
                    self.send(b"m6\n")
                    self.send(b"k")
                self.began = time.time()
                self.process = subprocess.Popen([str(PROGRAM), str(int(mute)), str(int(clean)), str(EQ)],
                                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
                threading.Thread(target=self.run, args=(self.process,), daemon=True).start()
        except (OSError, subprocess.SubprocessError):
            self.error = "Mac の音を受け取るプログラムを作れなかった (Xcode のコマンドラインツールがいる)"
        self.tell()

    def set_clean(self, clean):
        self.clean = clean
        process = self.process
        if process:
            try:
                process.stdin.write(b"c%d\n" % clean)
            except OSError:
                pass
        self.tell()

    def stop(self, error=""):
        with self.lock:
            process, self.process = self.process, None
        if not process:
            return
        self.error = error
        try:
            process.stdin.close()  # it gives the speakers back and ends
            process.wait(2)
        except (OSError, subprocess.TimeoutExpired):
            process.kill()
        self.wave.clear()
        self.tell()

    def update(self, state):  # for every "@" line
        if self.on and state["mode"] != KNOB and time.time() - self.began > 1.5:
            threading.Thread(target=self.stop, daemon=True).start()

    def run(self, process):
        count, odd = 0, b""
        while True:
            data = process.stdout.read(1024)
            if not data:
                break
            if process is not self.process:
                continue
            data = odd + data
            odd = data[len(data) & ~1:]
            sound = array.array("h", data[:len(data) & ~1])
            # The two clocks differ a little: leave out or repeat a sample now and then, where it shows least.
            waiting = self.wave.level + len(self.wave.queue) // 2
            count += len(sound)
            if count >= 400 and len(sound) > 2:
                count = 0
                at = min(range(len(sound) - 1), key=lambda i: abs(sound[i + 1] - sound[i]))
                if waiting > 2000:
                    del sound[at]
                elif 0 < waiting < 900:
                    sound.insert(at, sound[at])
            if waiting < 4500:
                self.wave.add(sound.tobytes())
        if process is self.process:
            self.stop("Mac の音を受け取れなかった。システム設定の「プライバシーとセキュリティ → 画面収録とシステムオーディオ録音」を確かめて。")
