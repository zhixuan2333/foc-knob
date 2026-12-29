"""Shows the knob in a web browser. Passes serial lines to the page and key commands back.

Run web/start.command, or: ~/.platformio/penv/bin/python web/server.py
Only this computer can open the page (127.0.0.1).
"""
import glob
import json
import pathlib
import queue
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import serial

import mac_volume
from music import RecordLink

PORT = 8765
HOSTS = {f"localhost:{PORT}", f"127.0.0.1:{PORT}"}
PAGE = pathlib.Path(__file__).with_name("index.html")
COMMAND = re.compile(r"[0kcvt?]|[sdmS]\d{1,3}|P\d{1,4}(,\d{1,4}){7}")
FIELDS = ("mode busy feel strength damping index x angle rpm push vbus temp driverOk calibrated").split()

clients = set()
lock = threading.Lock()
board = None  # serial.Serial while connected
write_lock = threading.Lock()


class VolumeLink:
    """While the "Mac volume" feel runs, position 0..50 is the Mac's volume in steps of 2 %.

    The position is first set to the present volume, and only movements after that count,
    so that the volume never jumps.
    """

    FEEL = 21
    KNOB = 3

    def __init__(self):
        self.synced = self.moved = self.checked = 0.0
        self.index = 0

    def follow(self, port, volume):
        self.index = round(volume / 2)
        self.synced = time.time()
        port.write(b"i%d\n" % self.index)

    def update(self, port, state):  # with write_lock held
        if state["feel"] != self.FEEL or state["mode"] != self.KNOB:
            self.synced = 0.0
            return
        now = time.time()
        if not self.synced:
            volume = mac_volume.get()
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
            mac_volume.set(self.index * 2)
        elif now - self.moved > 0.6 and now - self.checked > 0.25:  # changed on the keyboard?
            self.checked = now
            volume = mac_volume.get()
            if volume is not None and abs(volume - self.index * 2) > 1:
                self.follow(port, volume)


volume_link = VolumeLink()


def send(data):
    port = board
    if port is not None:
        with write_lock:
            port.write(data)


def publish(kind, data):
    with lock:
        for q in clients:
            if q.qsize() < 200:  # a page that is asleep must not fill the memory
                q.put((kind, data))


record_link = RecordLink(send, publish)


def read_board():
    global board
    while True:
        try:
            ports = glob.glob("/dev/cu.usbmodem*")
            if not ports:
                raise OSError("USB がつながっていない")
            with serial.Serial(ports[0], 115200, timeout=0.5, exclusive=True) as port:
                time.sleep(0.2)
                board = port
                heard = asked = 0.0
                while True:
                    line = port.readline().decode(errors="replace").strip()
                    now = time.time()
                    if line.startswith("@"):
                        values = line[1:].split(",")
                        if len(values) == len(FIELDS):
                            heard = now
                            state = dict(zip(FIELDS, map(int, values)))
                            with write_lock:
                                volume_link.update(port, state)
                            record_link.update(state)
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
            board = None
            record_link.active = False
            text = str(error)
            busy = "exclusively lock" in text or "Resource busy" in text
            publish("lost", "ほかのプログラムがボードを使っている (pio device monitor を閉じて)" if busy
                    else text if "USB" in text else "USB が切れた")
            time.sleep(1)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, code, body=b"", kind="text/plain; charset=utf-8"):
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.headers.get("Host") not in HOSTS:
            return self.reply(403)
        if self.path == "/":
            return self.reply(200, PAGE.read_bytes(), "text/html; charset=utf-8")
        if self.path != "/events":
            return self.reply(404)
        q = queue.Queue()
        with lock:
            clients.add(q)
        try:
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            while True:
                try:
                    kind, data = q.get(timeout=5)
                    text = f"event: {kind}\ndata: {json.dumps(data, ensure_ascii=False)}\n\n"
                except queue.Empty:
                    text = ": still here\n\n"
                self.wfile.write(text.encode())
                self.wfile.flush()
        except OSError:
            pass
        finally:
            with lock:
                clients.discard(q)

    def do_POST(self):
        # The extra header keeps other web sites from moving the motor.
        if self.headers.get("Host") not in HOSTS or self.headers.get("X-Knob") != "1":
            return self.reply(403)
        size = int(self.headers.get("Content-Length") or 0)
        command = self.rfile.read(min(size, 60)).decode(errors="replace")
        if self.path != "/command" or not COMMAND.fullmatch(command):
            return self.reply(400)
        if command[0] == "S":  # S100 = one turn of the record is 10.0 seconds; not for the board
            record_link.seconds = max(1.8, min(60.0, int(command[1:]) / 10))
            return self.reply(204)
        port = board
        if port is None:
            return self.reply(503)
        try:
            with write_lock:
                port.write(command.encode() + (b"\n" if command[0] in "sdmP" else b""))
                if command[0] in "kmP":  # the board starts again from the middle position
                    volume_link.synced = 0.0
        except OSError:
            return self.reply(503)
        self.reply(204)


if __name__ == "__main__":
    server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    server.daemon_threads = True
    threading.Thread(target=read_board, daemon=True).start()
    print(f"http://localhost:{PORT}  (Ctrl+C で終了)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
