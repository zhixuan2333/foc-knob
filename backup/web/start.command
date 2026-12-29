#!/bin/sh
# Double-click to open the knob's control page.
cd "$(dirname "$0")" || exit 1
(sleep 1; open http://localhost:8765) &
exec "$HOME/.platformio/penv/bin/python" server.py
