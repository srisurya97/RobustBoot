#!/usr/bin/env bash
# RobustBoot's operations on a simulated phone: a finished image's own ramdisk in a container, a loop disk with the phone's
# partitions. It finds script mistakes without a phone; the screens, touch, Wi-Fi and the unlock it cannot test. Run it
# before every image goes to a phone.
#   tools/sim/run.sh <image> <vendor/codename> [ops|fastboot|addons|addons-old]      all without a name; the whole output in ../build/sim-<name>.txt
#   SIM_ROM=<Android zip> tools/sim/run.sh <image> <vendor/codename> rom      a real zip without a super partition
#   SIM_ROM=<Android zip> tools/sim/run.sh <image> <vendor/codename> own      the same into the phone's own partitions
set -euo pipefail
cd "$(dirname "$0")/../.."
IMG=${1:?image} DEV=${2:?vendor/codename}; WHAT=${3:-ops fastboot addons addons-old}
[ -f "devices/$DEV/device.env" ] || { echo "no device $DEV"; exit 1; }
B=$(cd ../build && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
python3 -I - "$IMG" "$T/ramdisk.cpio" <<'P'
import sys, struct, gzip
d = open(sys.argv[1], 'rb').read()
ks, _, rs = struct.unpack('<III', d[8:20]); p = struct.unpack('<I', d[36:40])[0]; k = (ks + p - 1) // p
open(sys.argv[2], 'wb').write(gzip.decompress(d[p * (1 + k):p * (1 + k) + rs]))
P
[ -z "${SIM_ADDON:-}" ] || cp "$SIM_ADDON" "$T/addon.zip"
docker image inspect robustboot-sim:1 >/dev/null 2>&1 || docker build -q -t robustboot-sim:1 - <<'D' >/dev/null
FROM robustboot-kernel:1
RUN apt-get update -qq && apt-get install -y -qq gdisk e2fsprogs fastboot android-sdk-libsparse-utils
D
rom=(); [ -z "${SIM_ROM:-}" ] || rom=(-v "$(cd "$(dirname "$SIM_ROM")" && pwd)/$(basename "$SIM_ROM"):/rom.zip:ro")
for w in $WHAT; do
    # its volume keeps loop disks off the container's overlay; everything in it is made anew
    docker run --rm --privileged --cgroupns=host -v rb-sim:/v -v "$T:/s:ro" -v "$PWD/tools/sim:/sim:ro" ${rom[@]+"${rom[@]}"} -e SIM_DEVICE="${DEV##*/}" robustboot-sim:1 bash -c '
        rm -rf /v/root.* /v/sim.*; d=$(mktemp -d /v/root.XXXX); (cd $d; cpio -idm --quiet < /s/ramdisk.cpio); echo $d > /v/current
        case '$w' in *-old) export OLD=/tmp/oldkernel ;; esac; bash /sim/'${w%-old}'.sh' > "$B/sim-$w.txt" 2>&1 || true
    ok=$(grep -c '^ok ' "$B/sim-$w.txt" || true); no=$(grep -c '^FAIL' "$B/sim-$w.txt" || true)
    echo "$w: $ok ok, $no failed"; grep -A4 '^FAIL' "$B/sim-$w.txt" | head -40 || true
    [ "$no" = 0 ] && [ "$ok" -gt 0 ] || bad=1
done
exit $bad
