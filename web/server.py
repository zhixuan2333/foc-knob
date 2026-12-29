"""Shows the knob in a web browser. Passes serial lines to the page and key commands back.

Run web/start.command, or: ~/.platformio/penv/bin/python web/server.py
Only this computer can open the page (127.0.0.1).

For tests (see web/fake_board.py): KNOB_SERIAL = path of the serial port, KNOB_HTTP_PORT = port of the
page, KNOB_DRY=1 = leave this Mac's volume, windows, Music app and the motor's tone correction alone.
"""
import array
import base64
import collections
import glob
import json
import os
import pathlib
import queue
import re
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import serial

import mac_audio
import mac_scroll
import mac_volume
from music import RecordLink

PORT = int(os.environ.get("KNOB_HTTP_PORT", 8765))
SERIAL_PORT = os.environ.get("KNOB_SERIAL")
DRY = os.environ.get("KNOB_DRY") == "1"
HOSTS = {f"localhost:{PORT}", f"127.0.0.1:{PORT}"}
FOLDER = pathlib.Path(__file__).parent
HTML, CSS, JS = (f"text/{kind}; charset=utf-8" for kind in ("html", "css", "javascript"))
FILES = {"/": ("index.html", HTML), "/panels.css": ("panels.css", CSS)}
FILES.update({f"/{name}.js": (f"{name}.js", JS) for name in (
    "panels", "displays", "motion", "safe", "scratch", "scratch-worklet", "sing", "motor-audio", "fishing", "mac", "spectrum")})

COMMAND = re.compile(r"[0kcvt?O]|[sdmSi]\d{1,3}|P\d{1,4}(,\d{1,4}){7}(,[01])?|Z-?\d{1,3}(,-?\d{1,3}){31}|G-?\d{1,7}|[wU]-?\d{1,3}|B\d{1,3}"
                     r"|H(-1|\d{1,2})|T\d{1,4},\d{1,4},\d{1,3}|E1|Y\d{2,4},[01]|A0|A1,[01],[01],[01]|C[01]|L|V\d{1,3}", re.ASCII)
LIMITS = {"V": 100, "m": 33, "w": 400, "U": 100, "B": 100}
DRIVING = "GUwBHTE"  # these move the motor or belong to a running feature: only from the page that started it
QUIET = {"U": b"U0\n", "w": b"w0\n", "H": b"H-1\n", "T": b"T0,0,0\n"}
PAGE_ID = re.compile(r"[0-9a-f]{16}", re.ASCII)
BAUD = 921600
KNOB = 3  # state["mode"] while the dial runs
FIELDS = ("mode busy feel strength damping index x angle rpm push vbus temp driverOk calibrated curve").split()

if DRY:
    pretend = {"volume": 40, "scrolled": 0}
    mac_audio.EQ = pathlib.Path(tempfile.mkdtemp()) / "motor-eq.json"
    mac_volume.get = lambda: pretend["volume"]
    mac_volume.set = lambda percent: pretend.update(volume=percent)
    mac_scroll.allowed = lambda: os.environ.get("KNOB_DRY_ALLOWED", "1") == "1"
    mac_scroll.scroll = lambda pixels: pretend.update(scrolled=pretend["scrolled"] + pixels)

clients = {}  # queue: id of the page
lock = threading.Lock()
board = None  # serial.Serial while connected
running = False  # the dial is on
write_lock = threading.Lock()


class VolumeLink:
    """While the "Mac volume" feel runs, position 0..50 is the Mac's volume in steps of 2 %.

    The position is first set to the present volume, and only movements after that count,
    so that the volume never jumps. After L it is the volume of what the motor plays instead.
    """

    FEEL = 21

    def __init__(self):
        self.synced = self.moved = self.checked = 0.0
        self.index = 0
        self.motor = False

    def take(self, running):
        """The dial becomes the volume knob of the motor's own sound."""
        with write_lock:
            self.motor, self.synced = True, 0.0
            if board is not None:
                board.write(b"m%d\n" % self.FEEL + (b"" if running else b"k"))

    def get(self):
        return wave_link.volume if self.motor else mac_volume.get()

    def set(self, volume):
        if self.motor:
            wave_link.volume = volume
            mac_link.tell()
        else:
            mac_volume.set(volume)

    def follow(self, port, volume):
        self.index = round(volume / 2)
        self.synced = time.time()
        port.write(b"i%d\n" % self.index)

    def update(self, port, state):  # with write_lock held
        if state["feel"] != self.FEEL or state["mode"] != KNOB:
            self.synced = 0.0
            return
        now = time.time()
        if not self.synced:
            volume = self.get()
            if volume is not None:
                self.follow(port, volume)
            elif now - self.checked > 3:
                self.checked = now
                publish("log", "今の音の出力先は、Mac から音量を変えられない")
        elif now - self.synced < 0.3:
            pass  # the board may not have got the new position yet
        elif state["index"] != self.index:
            self.index = state["index"]
            self.moved = now
            self.set(self.index * 2)
        elif now - self.moved > 0.6 and now - self.checked > 0.25:  # changed on the keyboard?
            self.checked = now
            volume = self.get()
            if volume is not None and abs(volume - self.index * 2) > 1:
                self.follow(port, volume)


volume_link = VolumeLink()


class ScrollLink:
    """While the "scroll" feel runs, turning the knob scrolls what is under the pointer."""

    FEEL = 26

    def __init__(self):
        self.per_turn, self.direction = 1200, 1  # pixels, 1 = clockwise goes down the page
        self.active = self.allowed = False
        self.last = None    # turned, 0.1 degrees
        self.waiting = 0.0  # pixels not yet sent
        self.checked = 0.0

    def update(self, state):  # for every "@" line
        active = state["feel"] == self.FEEL and state["mode"] == KNOB
        if active != self.active:
            self.active, self.last, self.waiting, self.checked = active, None, 0.0, 0.0
        now = time.time()
        if active and now - self.checked > 1:
            self.checked = now
            self.allowed = mac_scroll.allowed()
            publish("scroll", {"allowed": self.allowed, **({"pixels": pretend["scrolled"]} if DRY else {})})

    def turn(self, turned):  # for every "#" line, 100 times a second
        if not self.active or not self.allowed:
            self.last = None
            return
        step = 0 if self.last is None else turned - self.last
        self.last = turned
        if abs(step) < 900:  # more is a new start of the count, not a movement
            self.waiting += step / 3600 * self.per_turn * self.direction
        pixels = int(self.waiting * 0.35) or int(self.waiting)  # spread over some 30 ms
        if pixels:
            self.waiting -= pixels
            mac_scroll.scroll(pixels)


class TurnStream:
    """Asks for the "#" lines only while something needs them, and again after the board was reset."""

    FEELS = {24, 26, 27, 32}

    def __init__(self):
        self.wanted_until = 0.0  # a page asked for it (E1), to record in another feel
        self.on = False
        self.known = False  # whether this board has ever sent them
        self.heard = self.asked = 0.0

    def update(self, port, state):  # with write_lock held
        now = time.time()
        need = state["mode"] == KNOB and (state["feel"] in self.FEELS or now < self.wanted_until)
        heard = now - self.heard < 0.3
        if need == heard and need == self.on or now - self.asked < 0.5:
            return
        if need and not heard or not need and (self.on or heard):
            self.asked = now
            port.write(b"E1\n" if need else b"E0\n")
        self.on = need


class WaveLink:
    """Hands recorded sound to the board: 20000 samples of two bytes a second, as evenly as the serial line allows.

    The board holds 2048 samples and tells how many are waiting ("~" lines). This keeps it near GOAL, one small
    frame at a time, so that other commands get in between. Only about a second waits here, so a stop is quick.
    """

    RATE, GOAL, FRAME, MOST = 20000, 1800, 64, 20000  # samples
    LINE = BAUD / 10  # bytes a second

    def __init__(self):
        self.queue = bytearray()
        self.lock = threading.Lock()
        self.more = threading.Event()
        self.level, self.level_at, self.underruns = 0, 0.0, 0
        self.travelling = collections.deque()  # (when it reaches the board, samples), and what went after the last report
        self.line_free = 0.0
        self.volume, self.loud = 100, 1.0  # wanted, and the factor in use
        self.taken = 0     # samples given to the board since the last stop
        self.began = 0.0
        self.told = 0.0
        self.shown = bytearray()  # for the picture on the page
        threading.Thread(target=self.run, daemon=True).start()

    def add(self, data):
        with self.lock:
            if len(self.queue) + len(data) > 2 * self.MOST:
                return False
            now = time.time()
            if not self.queue and now - max(self.level_at, self.began) > 0.5:  # after a silence
                self.began, self.level, self.level_at = now, 0, 0.0
                self.travelling.clear()
            self.queue += data
        self.more.set()
        return True

    def clear(self):
        with self.lock:
            self.queue.clear()
            self.travelling.clear()
            self.taken = self.level = 0
            self.level_at = 0.0

    def report(self, level, underruns):  # a "~" line
        now = time.time()
        with self.lock:
            self.level, self.level_at, self.underruns = level, now, underruns
            while self.travelling and self.travelling[0][0] < now - 0.003:
                self.travelling.popleft()
        if now - self.told > 0.09:
            self.told = now
            self.publish()

    def publish(self, error=""):
        publish("wave", {"queued": len(self.queue) // 2, "taken": self.taken, "level": self.level,
                         "underruns": self.underruns, "error": error})

    def waiting(self, now):
        """How many samples the board has or will have shortly."""
        played = (now - self.level_at) * self.RATE if self.level_at else 0
        return max(0, self.level - played) + sum(n for _, n in self.travelling)

    def louder(self, data):
        """The volume, moving evenly to a new value. Half way sounds like half."""
        wanted, had = (self.volume / 100) ** 1.7, self.loud
        if wanted == had == 1:
            return data
        sound = array.array("h", data)
        step = max(-0.03, min(0.03, wanted - had)) / len(sound)
        for i, v in enumerate(sound):
            sound[i] = int(v * (had + step * (i + 1)))
        self.loud = wanted if abs(wanted - had) <= 0.03 else had + step * len(sound)
        return sound.tobytes()

    def run(self):
        while True:
            self.more.wait()
            time.sleep(0.002)
            now = time.time()
            if not self.queue:
                self.more.clear()
                continue
            # An older firmware would take the sound for commands. One that sends "#" lines knows it.
            if not turn_stream.known or now - max(self.level_at, self.began) > 1.5:
                turn_stream.wanted_until = now + 1
                if now - self.began > 2:
                    self.clear()
                    self.publish("ボードが音を受け取らない")
                if not turn_stream.known:
                    continue
            try:
                while self.line_free < now + 0.004 and self.waiting(now) < self.GOAL and self.give(now):
                    pass
            except OSError:
                self.clear()

    def give(self, now):
        """One frame to the board; False when there is nothing left."""
        with write_lock:
            with self.lock:
                data = bytes(self.queue[:2 * self.FRAME])
                del self.queue[:2 * self.FRAME]
                if not data:
                    return False
                count = len(data) // 2
                self.line_free = max(self.line_free, now) + (len(data) + 4) / self.LINE
                self.travelling.append((self.line_free + 0.002, count))
                self.taken += count
            data = self.louder(data)
            if board is not None:
                board.write(bytes((0xA5, count, count ^ 0xFF)) + data + bytes((sum(data) & 0xFF,)))
        self.shown += bytes(b ^ 0x80 for b in data[1::2])  # the high bytes are enough for a picture
        if len(self.shown) >= 1000:
            publish("sent", base64.b64encode(self.shown).decode())
            self.shown.clear()
        return True


class Owner:
    """The page that drives the motor. Another page has to take over (O) before it can."""

    def __init__(self):
        self.page = None
        self.used = set()

    def take(self, page):
        if page != self.page:
            self.quiet()
            self.page = page
            publish("owner", page)

    def quiet(self):
        used, self.used = self.used, set()
        if "T" in used:
            wave_link.clear()
        try:
            for letter in sorted(used & set(QUIET)):
                send(QUIET[letter])
        except OSError:
            pass  # the board has gone as well

    def left(self, page):
        if page == self.page and page not in list(clients.values()):
            self.take(None)


scroll_link = ScrollLink()
turn_stream = TurnStream()
owner = Owner()
wave_link = WaveLink()


def send(data):
    port = board
    if port is not None:
        with write_lock:
            port.write(data)


def publish(kind, data):
    with lock:
        for q in clients:
            if q.qsize() < (30 if kind == "turn" else 200):  # a page that is asleep must not fill the memory
                q.put((kind, data))


record_link = RecordLink(send, publish)
mac_link = mac_audio.MacAudio(send, publish, wave_link, volume_link)
if DRY:
    record_link.player.ask = lambda line: {"state": "closed"}


def lines(port):
    """Lines as they come in, and "" at least twice a second."""
    rest = b""
    while True:
        rest += port.read(port.in_waiting or 1)
        *whole, rest = rest[-4000:].split(b"\n")
        yield from (line.decode(errors="replace").strip() for line in whole)
        if not whole:
            yield ""


def read_board():
    global board, running
    while True:
        try:
            ports = [SERIAL_PORT] if SERIAL_PORT else glob.glob("/dev/cu.usbmodem*")
            if not ports:
                raise OSError("USB がつながっていない")
            speed = 115200 if "/ttys" in ports[0] else BAUD  # macOS takes no 921600 for the pretend board, which has no speed
            with serial.Serial(ports[0], speed, timeout=0.5, exclusive=True) as port:
                time.sleep(0.2)
                board = port
                heard = asked = 0.0
                turn_stream.on = turn_stream.known = False
                for line in lines(port):
                    now = time.time()
                    if line.startswith("#"):
                        values = line[1:].split(",")
                        if len(values) == 3:
                            turned, speed, index = map(int, values)
                            turn_stream.heard, turn_stream.known = now, True
                            scroll_link.turn(turned)
                            publish("turn", [turned, speed, index, round(time.monotonic() * 1000)])
                    elif line.startswith("~"):
                        values = line[1:].split(",")
                        if len(values) == 2:
                            wave_link.report(*map(int, values))
                    elif line.startswith("@"):
                        values = line[1:].split(",")
                        if len(values) == len(FIELDS) - 1:
                            values.append("0")  # an older firmware, which must not be sent Z
                        if len(values) == len(FIELDS):
                            heard = now
                            state = dict(zip(FIELDS, map(int, values)))
                            with write_lock:
                                volume_link.update(port, state)
                                turn_stream.update(port, state)
                            scroll_link.update(state)
                            if state["mode"] != KNOB and wave_link.queue:
                                wave_link.clear()
                            record_link.update(state)
                            mac_link.update(state)
                            running = state["mode"] == KNOB
                            publish("state", state)
                    elif line:
                        publish("log", line)
                    # Ask for the stream at the start and after a reset. Any key stops a running
                    # test, but the stream goes on during tests, so this never cuts one short.
                    if now - heard > 2 and now - asked > 2:
                        asked = now
                        with write_lock:
                            port.write(b"J")
                        if heard:
                            publish("lost", "ボードから返事がない")
        except (OSError, ValueError) as error:  # SerialException is an OSError
            board, running = None, False
            mac_link.stop()
            wave_link.clear()
            record_link.active = False
            text = str(error)
            busy = "exclusively lock" in text or "Resource busy" in text
            publish("lost", "ほかのプログラムがボードを使っている (pio device monitor を閉じて)" if busy
                    else text if "USB" in text else "USB が切れた")
            time.sleep(1)


def allowed(command):
    if not COMMAND.fullmatch(command):
        return False
    letter, rest = command[0], command[1:]
    if letter in LIMITS:
        return abs(int(rest)) <= LIMITS[letter]
    if letter == "T":
        pitch, length, force = map(int, rest.split(","))
        return command == "T0,0,0" or ((pitch == 0 or 60 <= pitch <= 2000) and 10 <= length <= 2000 and force <= 100)
    return True


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"  # one connection for many commands
    timeout = 60

    def log_message(self, *args):
        pass

    def reply(self, code, body=b"", kind="text/plain; charset=utf-8"):
        self.send_response(code)
        if code != 204:
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.headers.get("Host") not in HOSTS:
            return self.reply(403)
        if self.path == "/eq":
            return self.reply(200, mac_audio.load_eq(), "application/json")
        if self.path in FILES:
            name, kind = FILES[self.path]
            return self.reply(200, (FOLDER / name).read_bytes(), kind)
        path, _, page = self.path.partition("?page=")
        if path != "/events" or not (page == "" or PAGE_ID.fullmatch(page)):
            return self.reply(404)
        q = queue.Queue()
        q.put(("owner", owner.page))
        q.put(("mac", mac_link.news()))
        with lock:
            clients[q] = page
        self.close_connection = True
        try:
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Connection", "close")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            while True:
                text = ""
                try:
                    kind, data = q.get(timeout=5)
                    while True:
                        text += f"event: {kind}\ndata: {json.dumps(data, ensure_ascii=False)}\n\n"
                        kind, data = q.get_nowait()
                except queue.Empty:
                    text = text or ": still here\n\n"
                self.wfile.write(text.encode())
                self.wfile.flush()
        except OSError:
            pass
        finally:
            with lock:
                clients.pop(q, None)
            owner.left(page)

    def do_POST(self):
        # The extra header keeps other web sites from moving the motor.
        if self.headers.get("Host") not in HOSTS or self.headers.get("X-Knob") != "1":
            self.close_connection = True  # its body was not read
            return self.reply(403)
        size = self.headers.get("Content-Length") or "0"
        wave = self.path in ("/wave", "/eq")
        if not size.isascii() or not size.isdigit() or int(size) > (10000 if wave else 200):
            self.close_connection = True
            return self.reply(400)
        if self.path == "/eq":  # [[Hz, dB], ...]
            try:
                mac_audio.save_eq(json.loads(self.rfile.read(int(size))))
            except (ValueError, TypeError):
                return self.reply(400)
            return self.reply(204)
        if wave:  # 16 bit samples, 20000 a second
            data = self.rfile.read(int(size))
            if len(data) % 2:
                return self.reply(400)
            if not self.headers.get("X-Page") or self.headers.get("X-Page") != owner.page or board is None:
                return self.reply(409)
            mac_link.stop()
            owner.used.add("T")
            return self.reply(204 if wave_link.add(data) else 429)
        command = self.rfile.read(int(size)).decode(errors="replace")
        if self.path != "/command" or not allowed(command):
            return self.reply(400)
        page = self.headers.get("X-Page")
        if command == "O":
            if not page or page not in list(clients.values()):
                return self.reply(409)
            owner.take(page)
            return self.reply(204)
        if command[0] in DRIVING:
            if not page or page != owner.page:
                return self.reply(409)
            owner.used.add(command[0])
        if command[0] == "E":  # good for 3 seconds, TurnStream does the rest
            turn_stream.wanted_until = time.time() + 3
            return self.reply(204)
        if command[0] == "A":  # A1,1,0,1 = the Mac's sound to the motor: speakers silent, not clean but loud, the dial is its volume
            if command == "A0":
                mac_link.stop()
            elif board is None:
                return self.reply(503)
            else:
                _, mute, clean, knob = command.split(",")
                mac_link.start(mute == "1", clean == "1", knob == "1", running)
            return self.reply(204)
        if command[0] == "V":
            wave_link.volume = int(command[1:])
            mac_link.tell()
            return self.reply(204)
        if command[0] == "C":  # C1 = clean, C0 = loud
            mac_link.set_clean(command == "C1")
            return self.reply(204)
        if command == "L":  # the dial as the volume knob of what the motor plays
            volume_link.take(running)
            mac_link.tell()
            return self.reply(204)
        if command[0] == "Y":  # Y1200,0 = pixels per turn, reversed; not for the board
            per_turn, back = map(int, command[1:].split(","))
            scroll_link.per_turn, scroll_link.direction = max(100, min(6000, per_turn)), -1 if back else 1
            return self.reply(204)
        if command[0] == "S":  # S100 = one turn of the record is 10.0 seconds; not for the board
            record_link.seconds = max(1.8, min(60.0, int(command[1:]) / 10))
            return self.reply(204)
        port = board
        if port is None:
            return self.reply(503)
        if command == "T0,0,0":
            wave_link.clear()
        try:
            with write_lock:
                port.write(command.encode() + (b"\n" if len(command) > 1 else b""))
                if command[0] in "kmP":  # the board starts again from the middle position
                    volume_link.synced = 0.0
                    if command[0] != "k" and volume_link.motor:
                        volume_link.motor = False
                        mac_link.tell()
        except OSError:
            return self.reply(503)
        self.reply(204)


class Server(ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 64  # the page asks for all its files at once


if __name__ == "__main__":
    server = Server(("127.0.0.1", PORT), Handler)
    threading.Thread(target=read_board, daemon=True).start()
    print(f"http://localhost:{PORT}  (Ctrl+C で終了)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        mac_link.stop()
