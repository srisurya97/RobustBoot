#!/usr/bin/env bash
# tap.sh: inject a touchscreen tap over adb (multitouch protocol B), for testing UIs without a finger.
# Usage: tap.sh <adb-serial> <evdev> <x> <y>      e.g. tap.sh SERIAL /dev/input/event4 530 600
# No sendevent needed (RobustBoot's base has none): the events are written straight into the evdev node, which
# the kernel passes to every reader of the device, as sendevent does. 64-bit input_event (arm64, x86_64).
# The kernel drops an MT position equal to the slot's last one, and smooths one close to it (the driver's fuzz):
# a far-away position goes first, in a report of its own without a touch (apps ignore positions while no finger
# is down), then the tap. The finger stays down 0.1 s (past 0.4 s LVGL treats it as a long press).
set -euo pipefail
S=$1 DEV=$2 X=$3 Y=$4
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
python3 -I - "$X" "$Y" "$T" <<'EOF'
import struct, sys
x, y, out = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
def ev(t, c, v): return struct.pack('<qqHHi', 0, 0, t, c, v)   # timeval (the kernel stamps it), type, code, value
far = ev(3, 0x2f, 0) + ev(3, 0x35, x + 300 if x < 300 else x - 300) + ev(3, 0x36, y + 500 if y < 500 else y - 500) + ev(0, 0, 0)
down = ev(3, 0x39, 77) + ev(3, 0x35, x) + ev(3, 0x36, y) + ev(1, 0x14a, 1) + ev(0, 0, 0)
up = ev(3, 0x39, -1) + ev(1, 0x14a, 0) + ev(0, 0, 0)
open(out + '/down', 'wb').write(far + down)
open(out + '/up', 'wb').write(up)
EOF
adb -s "$S" push "$T/down" /tmp/rb-tap.down >/dev/null
adb -s "$S" push "$T/up" /tmp/rb-tap.up >/dev/null
# input kept open until the shell is done (sleep): RobustBoot's adbd stops a command when its input closes, which would
# leave the finger down
adb -s "$S" shell "cat /tmp/rb-tap.down > $DEV; sleep 0.1; cat /tmp/rb-tap.up > $DEV; rm -f /tmp/rb-tap.down /tmp/rb-tap.up" < <(sleep 1)
