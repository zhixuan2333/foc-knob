#!/bin/sh
# build.sh          build the firmware
# build.sh flash    build and write it to the board
set -e
here=$(cd "$(dirname "$0")" && pwd)

cd "${ZEPHYR_WORKSPACE:-$HOME/zephyrproject}"
. .venv/bin/activate
export ZEPHYR_SDK_INSTALL_DIR="${ZEPHYR_SDK_INSTALL_DIR:-$HOME/zephyr-sdk-1.0.1}"
west build -b nucleo_f302r8 -d "$here/build" "$here"

if [ "$1" = flash ]; then
  # Erases only the pages it writes, so the calibration in the last page stays.
  openocd -f interface/stlink.cfg -f target/stm32f3x.cfg \
    -c "program $here/build/zephyr/zephyr.hex verify reset exit"
fi
