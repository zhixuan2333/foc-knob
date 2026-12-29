#!/bin/sh
# build.sh                  build for the MiToot 2804
# build.sh flash            build and write it to the board
# build.sh dial [flash]     the firmware for dial-ui/, the page of the Detent Dial
# build.sh any_motor [flash]  the 1.0 V variant for any other motor
set -e
here=$(cd "$(dirname "$0")" && pwd)
build="$here/build"
motor=""
if [ "$1" = any_motor ]; then
  motor=any_motor
  build="$here/build-any_motor"
  shift
fi
firmware=""
if [ "$1" = dial ]; then
  firmware=dial
  build="$here/build-dial"
  shift
fi

cd "${ZEPHYR_WORKSPACE:-$HOME/zephyrproject}"
. .venv/bin/activate
export ZEPHYR_SDK_INSTALL_DIR="${ZEPHYR_SDK_INSTALL_DIR:-$HOME/zephyr-sdk-1.0.1}"
west build -b nucleo_f302r8 -d "$build" "$here" -- -DKNOB_MOTOR="$motor" -DKNOB_FIRMWARE="$firmware"

if [ "$1" = flash ]; then
  # Erases only the pages it writes, so the calibration in the last page stays.
  openocd -f interface/stlink.cfg -f target/stm32f3x.cfg \
    -c "program $build/zephyr/zephyr.hex verify reset exit"
fi
