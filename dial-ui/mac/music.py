"""Controls the Music app through music.js."""
import json
import pathlib
import select
import subprocess

SCRIPT = pathlib.Path(__file__).with_name("music.js")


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
