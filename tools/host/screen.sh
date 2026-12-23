#!/usr/bin/env bash
# RobustBoot's screen in this computer's browser, with mouse and keyboard (core/rb-ui/src/remote.c). The phone is in
# RobustBoot, on the cable or reached with `adb connect <address>:5555`.
#   tools/host/screen.sh [adb serial or address]
set -euo pipefail
P=8790
N=$(adb devices | awk 'NR > 1 && $2 == "device" {print $1}')
D=${1:-$N}
[ -n "$D" ] || { echo "no phone: adb devices lists none"; exit 1; }
[ "$(echo "$D" | wc -l)" -eq 1 ] || { echo "more than one phone, say which:"; echo "$N"; exit 1; }
adb -s "$D" forward tcp:$P tcp:$P >/dev/null
U=http://localhost:$P
curl -s -o /dev/null --max-time 5 $U/ || { echo "the phone does not answer: is it in RobustBoot 0.5.9 or newer?"; exit 1; }
echo "$U"
if command -v open >/dev/null; then open $U; elif command -v xdg-open >/dev/null; then xdg-open $U; fi
