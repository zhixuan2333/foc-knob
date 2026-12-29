"""Serves the page (dist/) and lets its foc-knob tab reach this Mac: volume, scrolling, the Music app and what
the Mac plays. The page itself holds the serial port, so nothing here talks to the board.

Run start.command, or: python3 dial-ui/server.py. Only this computer can open it (127.0.0.1).
For tests: KNOB_HTTP_PORT = port, KNOB_DRY=1 = leave the volume, the windows, the Music app and the tone correction alone.
"""
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import threading
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

FOLDER = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(FOLDER.parent / "web"))
import mac_audio  # noqa: E402
import mac_scroll  # noqa: E402
import mac_volume  # noqa: E402
from music import Player  # noqa: E402

PORT = int(os.environ.get("KNOB_HTTP_PORT", 8770))
HOSTS = {f"localhost:{PORT}", f"127.0.0.1:{PORT}"}
MUSIC = re.compile(r"\?|pause|play|seek \d{1,6}(\.\d{1,3})?", re.ASCII)

player, player_lock = Player(), threading.Lock()
ask_player = player.ask

if os.environ.get("KNOB_DRY") == "1":
    pretend = {"volume": 40, "scrolled": 0, "state": "playing", "position": 30.0, "length": 200.0, "name": "Test", "artist": "Nobody"}
    mac_audio.EQ = pathlib.Path(tempfile.mkdtemp()) / "motor-eq.json"
    mac_volume.get = lambda: pretend["volume"]
    mac_volume.set = lambda percent: pretend.update(volume=percent)
    mac_scroll.allowed = lambda: True
    mac_scroll.scroll = lambda pixels: pretend.update(scrolled=pretend["scrolled"] + pixels)

    def ask_player(line):
        if line.startswith("seek"):
            pretend["position"] = float(line[5:])
        elif line != "?":
            pretend["state"] = {"play": "playing", "pause": "paused"}[line]
        return {k: pretend[k] for k in ("state", "position", "length", "name", "artist")}


class Listener:
    """mac_audio.swift, which hands over what the Mac plays. Only one at a time."""

    def __init__(self):
        self.process = None
        self.lock = threading.Lock()

    def start(self, mute, clean):
        with self.lock:
            self.end(self.process)
            program, source = mac_audio.PROGRAM, mac_audio.SOURCE
            if not program.exists() or program.stat().st_mtime < source.stat().st_mtime:
                program.parent.mkdir(exist_ok=True)
                subprocess.run(["swiftc", "-O", "-o", str(program), str(source)], check=True, capture_output=True, timeout=120)
            mac_audio.load_eq()
            self.process = subprocess.Popen([str(program), str(int(mute)), str(int(clean)), str(mac_audio.EQ)],
                                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
            return self.process

    def clean(self, clean):
        process = self.process
        if process:
            try:
                process.stdin.write(b"c%d\n" % clean)
            except (OSError, ValueError):
                pass

    @staticmethod
    def end(process):  # it gives the speakers their sound back
        if not process or process.poll() is not None:
            return
        try:
            process.stdin.close()
            process.wait(2)
        except (OSError, ValueError, subprocess.TimeoutExpired):
            process.kill()


listener = Listener()


class Handler(SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 60

    def __init__(self, *args):
        super().__init__(*args, directory=str(FOLDER / "dist"))

    def log_message(self, *args):
        pass

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def answer(self, code, data=None):
        body = data if isinstance(data, bytes) else json.dumps(data, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.headers.get("Host") not in HOSTS:
            return self.answer(403)
        return super().do_GET()

    def do_POST(self):
        size = self.headers.get("Content-Length") or "0"
        # The extra header keeps other web sites from using this.
        if self.headers.get("Host") not in HOSTS or self.headers.get("X-Knob") != "1" \
                or not size.isascii() or not size.isdigit() or int(size) > 10000:
            self.close_connection = True  # its body was not read
            return self.answer(403)
        try:
            body = json.loads(self.rfile.read(int(size)) or b"null")
            return self.use(self.path, body)
        except (ValueError, TypeError, KeyError):
            return self.answer(400)

    def use(self, path, body):
        if path == "/api/eq":  # null = read, or [[Hz, dB], ...]
            if body is not None:
                mac_audio.save_eq(body)
            return self.answer(200, mac_audio.load_eq())
        if path == "/api/volume":  # null = read, or 0..100
            if body is not None:
                mac_volume.set(max(0, min(100, int(body))))
            return self.answer(200, mac_volume.get())
        if path == "/api/scroll":  # pixels, 0 = only ask whether macOS allows it
            pixels, allowed = max(-4000, min(4000, int(body))), mac_scroll.allowed()
            if pixels and allowed:
                mac_scroll.scroll(pixels)
            return self.answer(200, allowed)
        if path == "/api/music":
            if not MUSIC.fullmatch(body):
                raise ValueError(body)
            with player_lock:
                return self.answer(200, ask_player(body))
        if path == "/api/mac-sound/clean":
            listener.clean(bool(body))
            return self.answer(200)
        if path == "/api/mac-sound":  # answers with 16 bit samples, 20000 a second, for as long as the page listens
            return self.mac_sound(bool(body["mute"]), bool(body["clean"]))
        return self.answer(404)

    def mac_sound(self, mute, clean):
        try:
            process = listener.start(mute, clean)
        except (OSError, subprocess.SubprocessError):
            return self.answer(503, "Mac の音を受け取るプログラムを作れなかった (Xcode のコマンドラインツールがいる)")
        self.close_connection = True
        try:
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Connection", "close")
            self.end_headers()
            while data := process.stdout.read(1024):
                self.wfile.write(data)
        except OSError:
            pass  # the page has gone
        finally:
            listener.end(process)


class Server(ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 64


if __name__ == "__main__":
    server = Server(("127.0.0.1", PORT), Handler)
    print(f"http://localhost:{PORT}  (Ctrl+C で終了)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        listener.end(listener.process)
