"""A pretend knob on a pseudo-terminal, to try the server and the page without the board.

    python web/fake_board.py            prints the port, for example /dev/ttys012
    KNOB_SERIAL=/dev/ttys012 KNOB_HTTP_PORT=8766 KNOB_DRY=1 python web/server.py

The movements are simple, not a model of the forces. The hand is moved by lines on stdin:
    turn 90 0.5    turn by 90 degrees within 0.5 s, then let go
    grip / free    hold the shaft still / let go
    push 200       drag it at 200 degrees/s until the next line
    warp 60        the timer feel runs 60 times as fast
    reset          as if the board had been restarted
    old            as if it had the firmware from before the drawn curves
    quit
With a file name as argument, the sound it was sent (0xA5) is written there as 16 bit samples.
"""
import collections
import os
import pty
import re
import select
import sys
import time
import tty

# step in degrees, positions (0 = endless), from the start
CLICKS = {0: (15, 0), 1: (6, 0), 2: (30, 10), 5: (60, 2), 7: (30, 0), 8: (15, 0), 9: (3, 0), 10: (15, 0), 11: (8.226, 32),
          12: (7, 32), 13: (45, 3), 14: (1, 256), 17: (10, 13), 18: (6, 60), 20: (15, 0), 21: (5.4, 51), 23: (15, 0),
          25: (3.6, 0), 26: (10, 0), 28: (2, 169), 29: (6, 61)}
FROM_START = {18, 19, 29}
SPRINGS = {4, 17, 18, 19, 31}
LAST = 33
DT = 0.01


class Board:
    def __init__(self, port):
        self.port = port
        self.shaft = 40.0
        self.turned_total = 0.0
        self.hand = None  # degrees/s, None = let go
        self.hand_until = None
        self.warp = 1
        self.old = False
        self.notes = collections.deque()
        self.wave_file = open(sys.argv[1], "wb") if len(sys.argv) > 1 else None
        self.underruns = 0
        self.reset()

    def silence(self):  # a change of the feel does not do this
        self.notes.clear()
        self.wave, self.sounding, self.wave_at = 0.0, False, -9.0

    def reset(self):
        self.mode = 0
        self.feel = 0
        self.strength, self.damping = 500, 20
        self.stream = self.turns = False
        self.custom = (15, 0)
        self.silence()
        self.begin()

    def begin(self):
        self.x = self.speed = 0.0
        self.place = 0
        self.goal, self.goal_at = 0.0, -9.0
        self.pull, self.pull_at = 0.0, -9.0
        self.drive, self.drive_at = 0.0, -9.0
        step, count = self.clicks()
        if count and self.feel not in FROM_START:
            self.place = 80 if self.feel == 28 else (count - 1) // 2
        elif self.feel == 3:
            self.x = 135.0

    def clicks(self):
        return self.custom if self.feel == LAST else CLICKS.get(self.feel, (0, 0))

    def say(self, text):
        os.write(self.port, (text + "\r\n").encode())

    def command(self, line):
        letter, rest = line[0], line[1:]
        now = time.monotonic()
        numbers = [int(n) for n in re.findall(r"-?\d+", rest)]
        if letter == "k":
            self.mode = 0 if self.mode == 3 else 3
            self.turned_total = 0.0
            self.silence()
            self.begin()
        elif letter == "0":
            self.mode = 0
            self.silence()
        elif letter == "J":
            self.stream = True
        elif letter == "E":
            self.turns = numbers[0] == 1
        elif letter == "m":
            self.feel = min(LAST, numbers[0])
            self.begin()
        elif letter == "P":
            self.feel, self.custom = LAST, (numbers[0] / 10, numbers[1])
            self.begin()
        elif letter == "s":
            self.strength = numbers[0]
        elif letter == "d":
            self.damping = numbers[0]
        elif letter == "i":
            self.place = numbers[0]
        elif letter == "G":
            self.goal, self.goal_at = numbers[0] / 10, now
        elif letter == "U":
            self.pull, self.pull_at = numbers[0], now
        elif letter == "w":
            self.drive, self.drive_at = numbers[0], now
        elif letter == "T" and numbers == [0, 0, 0]:
            self.silence()
        elif letter == "T" and self.mode == 3:
            if len(self.notes) >= 32:
                print("OVERFLOW", flush=True)
            self.notes.append(numbers[1] / 1000)
        print(f"{now:.3f} {line}", flush=True)

    def sound(self, data):
        if self.mode != 3:
            return
        self.wave_at = time.monotonic()
        self.wave += len(data) / 2
        if self.wave > 2048:
            print("OVERFLOW of the sound", flush=True)
            self.wave = 2048.0
        if self.wave >= 1024:
            self.sounding = True
        if self.wave_file:
            self.wave_file.write(data)
            self.wave_file.flush()

    def play(self, dt):
        if self.sounding:
            self.wave -= 20000 * dt
            if self.wave <= 0:
                self.wave, self.sounding = 0.0, False
                self.underruns += 1
                print("UNDERRUN", flush=True)

    def move(self):
        now = time.monotonic()
        if self.hand_until and now >= self.hand_until:
            self.hand = self.hand_until = None
        step, count = self.clicks()
        if self.mode != 3:
            self.speed = 0.0
        elif self.hand is not None:
            self.speed = self.hand
        elif self.feel == 24:
            gap = self.goal - self.turned_total if now - self.goal_at < 1 else 0
            self.speed = max(-500, min(500, gap * 15))
        elif self.feel in (22, 27):
            self.speed += ((self.drive if now - self.drive_at < 2 else 0) - self.speed) * 0.1
        elif self.feel == 32:
            pull = self.pull if now - self.pull_at < 0.3 else 0
            self.speed += (pull * 4 - self.speed) * 0.1
        elif self.feel == 29:
            minutes = self.place + self.x / 6
            self.speed = -0.1 * self.warp if minutes > 0 else 0
        elif self.feel in SPRINGS:
            self.speed = self.speed * 0.9 - self.position() * 1.5
        elif self.feel in (15, 23) and abs(self.speed) > 40:
            self.speed *= 0.99
        elif step:
            self.speed = -self.x * 12
        else:
            self.speed *= 0.9
        moved = self.speed * DT
        self.shaft += moved
        self.turned_total += moved
        self.x += moved
        while step and self.x > step * 0.55 and (not count or self.place < count - 1):
            self.x -= step
            self.place += 1
        while step and self.x < -step * 0.55 and (not count or self.place > 0):
            self.x += step
            self.place -= 1
        if self.notes and self.mode == 3:
            self.notes[0] -= DT
            if self.notes[0] <= 0:
                self.notes.popleft()

    def position(self):
        step, count = self.clicks()
        return (self.place - (0 if self.feel in FROM_START else (count - 1) / 2)) * step + self.x if step else self.x

    def report(self, tick):
        if self.turns and self.mode == 3:
            self.say(f"#{round(self.turned_total * 10)},{round(self.speed * 10)},{self.place}")
        if tick % 4 == 2 and (self.wave > 0 or time.monotonic() - self.wave_at < 0.1):
            self.say(f"~{round(self.wave)},{self.underruns}")
        if self.stream and tick % 4 == 0:
            self.say("@" + ",".join(str(round(v)) for v in (
                self.mode, 0, self.feel, self.strength, self.damping, self.place, self.x * 10, self.shaft % 360 * 10 % 3600,
                self.speed / 6, 0, 122, 31, 1, 1) + (() if self.old else (1,))))

    def by_hand(self, line):
        words = line.split()
        now = time.monotonic()
        if words[0] == "turn":
            self.hand = float(words[1]) / float(words[2])
            self.hand_until = now + float(words[2])
        elif words[0] == "push":
            self.hand, self.hand_until = float(words[1]), None
        elif words[0] == "grip":
            self.hand, self.hand_until = 0.0, None
        elif words[0] == "free":
            self.hand = self.hand_until = None
        elif words[0] == "warp":
            self.warp = float(words[1])
        elif words[0] == "old":
            self.old = True
        elif words[0] == "reset":
            self.reset()
        elif words[0] == "quit":
            sys.exit()


def main():
    master, slave = pty.openpty()
    tty.setraw(slave)
    os.set_blocking(master, False)
    print(os.ttyname(slave), flush=True)
    board = Board(master)
    waiting, typed = b"", ""
    inputs = [sys.stdin]
    tick, due = 0, time.monotonic()
    before, room = due, 0.0
    while True:
        ready = select.select(inputs, [], [], max(0, min(0.002, due - time.monotonic())))[0]
        now = time.monotonic()
        board.play(now - before)
        room = min(room + (now - before) * 92160, 1000)  # 921600 baud
        before = now
        if room >= 1:
            try:
                data = os.read(master, int(room))
            except BlockingIOError:
                data = b""
            room -= len(data)
            waiting += data
            while waiting:
                if waiting[0] == 0xA5:
                    if len(waiting) < 3 or len(waiting) < 4 + 2 * waiting[1]:
                        break
                    if waiting[2] != waiting[1] ^ 0xFF or sum(waiting[3:3 + 2 * waiting[1]]) & 0xFF != waiting[3 + 2 * waiting[1]]:
                        print("RUBBISH", waiting[:3], flush=True)
                    board.sound(waiting[3:3 + 2 * waiting[1]])
                    waiting = waiting[4 + 2 * waiting[1]:]
                    continue
                # single keys have no line end; commands with numbers do
                found = re.match(rb"\s+|([0kcvtnJj?])|([A-Za-z]-?\d[-\d,]*)\n", waiting)
                if not found:
                    if len(waiting) > 200:
                        print("RUBBISH", waiting, flush=True)
                        waiting = b""
                    break
                if found[1] or found[2]:
                    board.command((found[1] or found[2]).decode())
                waiting = waiting[found.end():]
        if sys.stdin in ready:
            text = os.read(0, 1000).decode()
            if not text:
                inputs.remove(sys.stdin)
            *whole, typed = (typed + text).split("\n")
            for line in filter(None, whole):
                board.by_hand(line)
        if time.monotonic() >= due:
            due += DT
            tick += 1
            board.move()
            try:
                board.report(tick)
            except BlockingIOError:
                pass  # nobody reads


if __name__ == "__main__":
    main()
