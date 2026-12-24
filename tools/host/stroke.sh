#!/usr/bin/env bash
# stroke.sh: one finger drawn through several points over adb (an unlock pattern), for testing without a finger.
# Usage: stroke.sh <adb-serial> <evdev> <x,y> <x,y> ...
set -euo pipefail
S=$1 DEV=$2; shift 2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
python3 -I - "$T" "$@" <<'EOF'
import struct, sys
out, pts = sys.argv[1], [tuple(map(int, a.split(','))) for a in sys.argv[2:]]
def ev(t, c, v): return struct.pack('<qqHHi', 0, 0, t, c, v)
def at(x, y): return ev(3, 0x35, x) + ev(3, 0x36, y)
way = [pts[0]] * 2
for (a, b), (c, d) in zip(pts, pts[1:]):
    n = max(6, int(((c - a) ** 2 + (d - b) ** 2) ** .5 // 25))
    way += [(a + (c - a) * i // n, b + (d - b) * i // n) for i in range(1, n + 1)] + [(c + 1, d)]
for i, (x, y) in enumerate(way):
    b = (ev(3, 0x2f, 0) + ev(3, 0x39, 79) + at(x, y) + ev(1, 0x14a, 1)) if i == 0 else at(x, y)
    open(f'{out}/{i:03d}', 'wb').write(b + ev(0, 0, 0))
open(f'{out}/999', 'wb').write(ev(3, 0x39, -1) + ev(1, 0x14a, 0) + ev(0, 0, 0))
EOF
adb -s "$S" shell 'rm -rf /tmp/rb-swipe; mkdir /tmp/rb-swipe'; adb -s "$S" push "$T"/. /tmp/rb-swipe/ >/dev/null 2>&1
adb -s "$S" shell "for f in /tmp/rb-swipe/*; do cat \$f > $DEV; sleep 0.02; done; rm -rf /tmp/rb-swipe" < <(sleep 4)
