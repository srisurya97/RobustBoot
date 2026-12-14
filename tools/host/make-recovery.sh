#!/usr/bin/env bash
# Build a RobustBoot recovery image: a TWRP-based recovery image (header v0) with rb-ui added to its ramdisk.
# Nothing here talks to a phone; test the result with `fastboot boot` before flashing it.
#   tools/host/make-recovery.sh <vendor/codename> <base recovery.img> <rb-ui binary> <model.txt> <out.img>
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -eq 5 ] || { sed -n 2,4p "$0"; exit 2; }
DEV=$1 BASE=$2 UI=$3 MODEL=$4 OUT=$5
ENV=devices/$DEV/device.env
[ -f "$ENV" ] || { echo "no device profile $ENV"; exit 1; }
# shellcheck disable=SC1090
. "$ENV"
for k in DISPLAY_DEVICE DISPLAY_PIXEL_FORMAT INPUT_TOUCH_NAME STORAGE_SD; do
  [ -n "${!k:-}" ] || { echo "$ENV: $k is not set"; exit 1; }
done
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
sed -e "s|@DISPLAY_DEVICE@|$DISPLAY_DEVICE|g" -e "s|@DISPLAY_PIXEL_FORMAT@|$DISPLAY_PIXEL_FORMAT|g" \
    -e "s|@INPUT_TOUCH_NAME@|$INPUT_TOUCH_NAME|g" -e "s|@STORAGE_SD@|$STORAGE_SD|g" \
    core/recovery/rb-ui-start.sh.in > "$T/rb-ui-start.sh"
grep -q "@[A-Z][A-Z_]*@" "$T/rb-ui-start.sh" && { echo "unfilled value in rb-ui-start.sh"; exit 1; }
python3 tools/host/bootimg.py ramdisk-add "$BASE" "$OUT" \
  "system/bin/rb-ui=$UI:755" "system/bin/rb-ui-start.sh=$T/rb-ui-start.sh:755" \
  "system/etc/init/robustboot.rc=core/recovery/robustboot.rc:644" "rb/model.txt=$MODEL:644"
python3 tools/host/bootimg.py info "$OUT"
shasum -a 256 "$OUT"
