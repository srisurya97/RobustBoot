#!/usr/bin/env bash
# tap.sh: inject a touchscreen tap over adb (multitouch protocol B), for testing UIs without a finger.
# Usage: tap.sh <adb-serial> <evdev> <x> <y>      e.g. tap.sh SERIAL /dev/input/event4 530 600
# Each sendevent is a new process (about 0.1 s on santoni), so the release alone keeps the finger down ~0.3 s.
# No extra pause: past 0.4 s LVGL treats it as a long press, and keyboards repeat the key.
set -euo pipefail
S=$1 DEV=$2 X=$3 Y=$4
adb -s "$S" shell -n "sendevent $DEV 3 47 0; sendevent $DEV 3 57 100; sendevent $DEV 3 53 $X; sendevent $DEV 3 54 $Y;
  sendevent $DEV 1 330 1; sendevent $DEV 0 0 0;
  sendevent $DEV 3 57 4294967295; sendevent $DEV 1 330 0; sendevent $DEV 0 0 0"
