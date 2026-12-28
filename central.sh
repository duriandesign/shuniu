#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
# Invalidate the previous receipt even if configuration fails before CMake.
receipt=work/central/shuniu.build
if [[ -d work/central ]]; then printf 'incomplete\n' > "$receipt"; fi
source work/venv/bin/activate
ids=$(python3 -B usb_identity.py)
read -r vid pid <<<"$ids"
export SOURCE_DATE_EPOCH=1797897600
export ZEPHYR_BASE="$PWD/work/zephyr" ZEPHYR_SDK_INSTALL_DIR="$PWD/work/zephyr-sdk-0.17.4" ZEPHYR_TOOLCHAIN_VARIANT=zephyr
layout="$PWD/receiver/lily58.overlay"
custom=OFF
if (( $# > 1 )); then echo 'Usage: [SHUNIU_BOARD=name] bash central.sh [layout.json]' >&2; exit 2; fi
# Receiver display board. The default is the tested Guition JC4827W543.
board=${SHUNIU_BOARD:-jc4827w543}
overlays="$PWD/receiver/receiver.overlay"
confs="$PWD/receiver/receiver.conf"
case $board in
  jc4827w543) ;;
  waveshare_lcd4)
    overlays+=";$PWD/receiver/waveshare_lcd4.overlay"
    confs+=";$PWD/receiver/waveshare_lcd4.conf" ;;
  waveshare_lcd4b)
    overlays+=";$PWD/receiver/waveshare_lcd4b.overlay"
    confs+=";$PWD/receiver/waveshare_lcd4.conf" ;;
  *) echo "Unknown SHUNIU_BOARD: $board (jc4827w543, waveshare_lcd4 or waveshare_lcd4b)" >&2; exit 2 ;;
esac
if (( $# )); then
  mkdir -p work/central
  python3 -B tools/layout.py "$1" --stage overlay
  layout="$PWD/work/central/layout.overlay"
  custom=ON
fi
cmake -GNinja -DSHUNIU_CUSTOM_LAYOUT="$custom" -DBUILD_VERSION=3568e1b6d5cd -S work/zapp -B work/central -DSHUNIU_VID="$vid" -DSHUNIU_PID="$pid" -DBOARD=esp32s3_devkitc/esp32s3/procpu -DZEPHYR_MODULES="$PWD/work/hal_xtensa;$PWD/work/hal_espressif;$PWD/work/mbedtls" -DSHUNIU_BOARD="$board" -DDTC_OVERLAY_FILE="$overlays;$layout" -DEXTRA_CONF_FILE="$confs"
if (( $# )); then python3 -B tools/layout.py "$1" --stage header; fi
cmake --build work/central -j4
image=work/central/zephyr/zmk.bin
[[ -s $image ]]
sum=$(sha256sum "$image")
printf '%s %s\n' "${sum%% *}" "$ids" > "$receipt"
printf 'Successful build: %s\n' "${sum%% *}"
printf 'Board: %s\n' "$board"
