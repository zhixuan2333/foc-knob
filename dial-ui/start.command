#!/bin/sh
# Double-click to open the page of the knob. The board needs the firmware of "zephyr/build.sh dial flash".
# Works in Dia, Chrome and Edge.
cd "$(dirname "$0")" || exit 1
if [ ! -d dist ]; then
  npm install --ignore-scripts && npm run setup:tweeq && npm run build || exit 1
fi
(sleep 1; open -a Dia http://localhost:8770 || open -a "Google Chrome" http://localhost:8770 || open http://localhost:8770) &
exec python3 server.py
