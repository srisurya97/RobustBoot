#!/usr/bin/env bash
# bench-ui.sh: rb-ui's frame times with 1, 2, 4 and 8 CPU cores online, on a phone running RobustBoot.
# Usage: bench-ui.sh <rb-ui binary>      RAM only; the running RobustUI is paused meanwhile, every core is back after.
set -euo pipefail
adb push "$1" /tmp/rb-ui-bench >/dev/null
adb shell 'chmod 755 /tmp/rb-ui-bench; P=$(pidof rb-ui); kill -STOP $P
C=/sys/devices/system/cpu
for n in 1 2 4 8; do
    for i in 1 2 3 4 5 6 7; do [ $i -lt $n ] && echo 1 > $C/cpu$i/online || echo 0 > $C/cpu$i/online; done 2>/dev/null
    sleep 1; echo "== cores online: $(cat $C/online)"
    RB_UI_BENCH=1 /tmp/rb-ui-bench --model /tmp/rb-model.txt --fb /dev/graphics/fb0 --fb-format RGBX_8888 2>/dev/null | grep " ms "
done
for i in 1 2 3 4 5 6 7; do echo 1 > $C/cpu$i/online; done; kill -CONT $P; rm -f /tmp/rb-ui-bench'
