#!/usr/bin/env bash
# install.sh <image>: Linux 7.4 as an ordinary entry of RobustBoot's boot menu, next to Android or any other system and started
# as they are. Over adb, from a running RobustBoot. It writes its own folder with the boot entries in /cache, nothing else.
set -euo pipefail
IMG=${1:?boot image}; : "${ANDROID_SERIAL:?which phone}"; D=$(cd "$(dirname "$0")/../../../../.." && pwd)/build/kernel-dist/xiaomi/mi8937/santoni-7.4
I=/cache/robustboot/items/linux-7.4; h=$(shasum -a 256 "$IMG" | cut -d' ' -f1)
adb shell "mkdir -p $I"; adb push "$IMG" $I/boot.img >/dev/null
[ "$(adb shell "sha256sum $I/boot.img | cut -d' ' -f1" | tr -d '\r')" = "$h" ] || { echo "the copy differs"; exit 1; }
adb shell "{ echo 'name=Linux 7.4'; echo kind=linux; echo 'kernel=$(cat "$D/version.txt")'; echo 'where=Internal eMMC (cache)'; echo sha256=$h; } > $I/item; sync"
echo "in the boot menu: Linux 7.4"
