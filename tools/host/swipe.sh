#!/usr/bin/env bash
# swipe.sh: a finger drawn straight over the touchscreen, for testing UIs (tap.sh explains the events).
# Usage: swipe.sh <adb-serial> <evdev> <x1> <y1> <x2> <y2>
set -euo pipefail
S=$1 DEV=$2; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
python3 -I - "$3" "$4" "$5" "$6" "$T" <<'EOF'
import struct, sys
x1, y1, x2, y2 = map(int, sys.argv[1:5]); out = sys.argv[5]
ev = lambda t, c, v: struct.pack('<qqHHi', 0, 0, t, c, v)
at = lambda x, y: ev(3, 0x35, x) + ev(3, 0x36, y)
n = 16
for i in range(n + 1):
    x, y = x1 + (x2 - x1) * i // n, y1 + (y2 - y1) * i // n
    b = (ev(3, 0x2f, 0) + ev(3, 0x39, 78) + at(x, y) + ev(1, 0x14a, 1)) if i == 0 else at(x, y)
    open(f'{out}/{i:02d}', 'wb').write(b + ev(0, 0, 0))
open(f'{out}/99', 'wb').write(ev(3, 0x39, -1) + ev(1, 0x14a, 0) + ev(0, 0, 0))
EOF
adb -s "$S" shell 'rm -rf /tmp/rb-swipe; mkdir /tmp/rb-swipe'; adb -s "$S" push "$T"/. /tmp/rb-swipe/ >/dev/null 2>&1
adb -s "$S" shell "for f in /tmp/rb-swipe/*; do cat \$f > $DEV; sleep 0.02; done; rm -rf /tmp/rb-swipe" < <(sleep 2)
