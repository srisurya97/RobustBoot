#!/bin/sh
# run.sh <first|next|last> <seed> <clean|cut>: one kernel's turn of the encryption write test, on a 300 MB scratch
# image on the phone's SD card (never /data). Start RobustBoot with one kernel, `first 1 clean`; restart with the other
# one, `next 2 cut`; and so on, `last` at the end. `cut` leaves the image as after a power loss.
# The two keys are random, for this test only; they stay in the work folder (default ../build/fs-crypt-test).
# Afterwards delete /sdcard1/robustboot-write-test on the phone.
set -e
[ $# = 3 ] || { sed -n '2,7p' "$0"; exit 2; }
cd "$(dirname "$0")"; H=$PWD; W=${W:-$H/../../../../build/fs-crypt-test}; mkdir -p "$W"; W=$(cd "$W" && pwd)
[ -f "$W/k.fs" ] || ( umask 077; head -c 64 /dev/urandom > "$W/k.md"; head -c 64 /dev/urandom > "$W/k.fs" )
docker run --rm -v "$H:/s:ro" -v "$W:/w" "${RBT_IMAGE:-robustboot-rbtools:1}" gcc -static -O2 -Wall -o /w/rb-fstest /s/rb-fstest.c 2>/dev/null
adb shell 'mkdir -p /tmp/wt'
adb push "$W/rb-fstest" "$W/k.md" "$W/k.fs" turn.sh /tmp/wt/ >/dev/null
adb shell "D=\$(grep mmcblk1 /proc/mounts | grep -E 'vfat|exfat' | head -1 | cut -d' ' -f2); [ -n \"\$D\" ] || { echo 'no SD card mounted'; exit 1; }; D=\$D/robustboot-write-test; mkdir -p \$D; /rb/bin/busybox sh /tmp/wt/turn.sh \$D $1 $2 $3 > /tmp/wt/log 2>&1; r=\$?; cat /tmp/wt/log; rm -f /tmp/wt/k.*; exit \$r"
