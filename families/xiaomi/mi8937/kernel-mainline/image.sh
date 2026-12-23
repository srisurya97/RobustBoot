#!/usr/bin/env bash
# A finished RobustBoot image with the mainline kernel in place of its own, for `fastboot boot` only (never flashed):
#   image.sh <RobustBoot image> <out> [label]        (a whole build: tools/host/build.sh mainline)
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd); RB=$(cd "$H/../../../.." && pwd); . "$H/source.env"
BOOTIMG_CMDLINE="$MAINLINE_CMDLINE" BOOTIMG_NAME="${3:-mainline}" python3 "$RB/tools/host/bootimg.py" swap-kernel "$1" \
    "$RB/../build/kernel-dist/xiaomi/mi8937/mainline-$MAINLINE_VERSION/Image.gz-dtb" "$2"
