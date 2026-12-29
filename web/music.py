"""The "record" feel: the knob is a turntable for the Music app.

While a song plays the motor turns the knob at 1 turn per `seconds`. Holding it pauses the song,
turning it moves the song by the same amount, letting go plays on.
"""
import json
import pathlib
import select
import subprocess
import threading
import time

SCRIPT = pathlib.Path(__file__).with_name("music.js")
FEEL = 22
KNOB = 3


class Player:
    def __init__(self):
        self.process = None

    def ask(self, line):
        try:
            if self.process is None or self.process.poll() is not None:
                self.process = subprocess.Popen(["osascript", "-l", "JavaScript", str(SCRIPT)], stdin=subprocess.PIPE,
                                                stdout=subprocess.PIPE, text=True, bufsize=1)
            self.process.stdin.write(line + "\n")
            self.process.stdin.flush()
            # long, because the first time macOS asks the person for permission
            if select.select([self.process.stdout], [], [], 30)[0]:
                return json.loads(self.process.stdout.readline())
        except (OSError, ValueError):
            pass
        if self.process:
            self.process.kill()
        self.process = None
        return {"state": "error"}


class RecordLink:
    def __init__(self, send, publish):
        self.send, self.publish = send, publish  # send(bytes) to the board
        self.seconds = 10.0  # of music in one turn
        self.active = False
        self.turned = 0.0    # degrees since the start, clockwise is forward
        self.speed = 0.0     # deg/s, smoothed
        self.angle = self.time = None
        self.player = Player()
        threading.Thread(target=self.run, daemon=True).start()

    def update(self, state):  # for every line from the board
        now = time.time()
        angle = state["angle"] / 10
        if self.angle is not None and now - self.time < 0.5:
            step = (angle - self.angle + 180) % 360 - 180
            dt = max(now - self.time, 0.02)
            self.turned += step
            self.speed += (step / dt - self.speed) * dt / (0.1 + dt)
        else:
            self.speed = 0.0
        self.angle, self.time = angle, now
        self.active = state["feel"] == FEEL and state["mode"] == KNOB

    def run(self):
        while True:
            if self.active:
                try:
                    self.session()
                except Exception as error:  # keep the thread alive, and show what went wrong
                    self.publish("log", f"レコード: {error!r}")
                    time.sleep(1)
            time.sleep(0.05)

    def session(self):
        info, held, still_since = {}, False, None
        base = asked = driven = sought = 0.0      # song position at time `asked`
        settle = time.time() + 1.0                # the motor needs a moment to come up to speed
        off = 0.0                                 # seconds the song should still be moved by
        turned, last = self.turned, time.time()
        playing = False
        while self.active:
            time.sleep(0.03)
            now = time.time()
            if now - asked > 0.5:
                info = self.player.ask("?")
                asked = now = time.time()
                base = info.get("position") or 0.0
                was, playing = playing, info["state"] == "playing" or (held and info["state"] == "paused")
                if playing != was:
                    settle = now + 1.0
                self.publish("music", {**info, "seconds": self.seconds, "held": held})
            nominal = 360 / self.seconds if playing else 0.0
            if now - driven > 0.4:
                driven = now
                self.send(b"w%d\n" % round(nominal))
            step, self_dt = self.turned - turned, now - last
            turned, last = self.turned, now
            if now < settle or "length" not in info:
                off = 0.0
                continue

            if playing:
                if abs(self.speed) > 0.3 * nominal:
                    still_since = None
                elif still_since is None:
                    still_since = now
                hold = still_since is not None and now - still_since > 0.15
                if hold != held:
                    held = hold
                    reply = self.player.ask("pause" if held else "play")
                    asked = time.time()
                    base = reply.get("position") or base
                    self.publish("music", {**info, **reply, "seconds": self.seconds, "held": held})
            off += step * self.seconds / 360
            if playing and not held:
                off -= self_dt
                if abs(self.speed - nominal) < 0.2 * nominal and abs(off) < 0.5:
                    off *= 0.8  # at its own speed: only small measuring errors
            if abs(off) > 0.1 and now - sought > 0.1:
                position = base + (now - asked if playing and not held else 0.0) + off
                reply = self.player.ask("seek %.3f" % max(0.0, min(info["length"] - 0.5, position)))
                asked = sought = time.time()
                base = reply.get("position") or 0.0
                off = 0.0
                self.publish("music", {**info, **reply, "seconds": self.seconds, "held": held})
        if held:
            self.player.ask("play")
