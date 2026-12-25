#!/usr/bin/env bash
# start.sh <image> [keep]: a trial, over adb from a running RobustBoot, with nobody at the phone. No boot entry: the image goes to
# /cache, with santoni.minutes=5 on its command line (it returns by itself unless reached; keep: tell it to stay). README.md
#   ANDROID_SERIAL=<serial> ./start.sh ../../../../../build/santoni.img keep
set -uo pipefail
IMG=${1:?boot image}; : "${ANDROID_SERIAL:?which phone}"; H=$(cd "$(dirname "$0")/../../../../tools/host" && pwd); W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
nap() { perl -e 'select undef,undef,undef,shift' "$1"; }
# adb servers on this computer: its usual one, or a second one at 5099 when that has lost the phone
a() { perl -e 'alarm shift; exec @ARGV' 25 adb shell "$@" 2>/dev/null | tr -d '\r'; }
find_it() { local p; for p in ${ANDROID_ADB_SERVER_PORT:-} 5037 5099; do export ANDROID_ADB_SERVER_PORT=$p; [ "$(a echo y)" = y ] && return 0; done; return 1; }
find_it; [ -n "$(a 'getprop ro.robustboot.build')" ] || { echo "RobustBoot does not answer"; exit 1; }
for q in $(seq 1 30); do [ -z "$(a '[ -L /tmp/rb-op.lock ] && echo b')" ] && break; [ $q = 30 ] && { echo "a job is running"; exit 1; }; nap 2; done
python3 "$H/bootimg.py" unpack "$IMG" "$W/u" >/dev/null; c=$(python3 "$H/bootimg.py" info "$IMG" | sed -n 's/^cmdline: *//p')
BOOTIMG_CMDLINE="$c santoni.minutes=5" python3 "$H/bootimg.py" swap-kernel "$IMG" "$W/u/kernel" "$W/t.img" >/dev/null || exit 1
I=/cache/santoni-trial.img; for q in 1 2 3; do adb push "$W/t.img" $I >/dev/null && break; [ $q = 3 ] && exit 1; nap 3; done
[ "$(a "sha256sum $I | cut -d' ' -f1")" = "$(shasum -a 256 "$W/t.img" | cut -d' ' -f1)" ] || { echo "the copy differs"; exit 1; }
b=$(a cat /proc/sys/kernel/random/boot_id); a "sh /system/bin/rb-kexec-boot.sh $I; tail -1 /tmp/rb-boot.status"
t=$(date +%s)
while [ $(($(date +%s) - t)) -lt 420 ]; do
    nap 2; find_it || continue; n=$(a cat /proc/sys/kernel/random/boot_id); [ ${#n} = 36 ] && [ "$n" != "$b" ] || continue
    if a 'cat /proc/version' | grep -q -- "-santoni"; then [ "${2:-}" = keep ] && a 'touch /run/stay'; echo "RUNS after $(($(date +%s) - t)) s: $(a uname -r)"; exit 0; fi
    [ -z "$(a 'ls /cache/robustboot/start-next 2>/dev/null')" ] && [ "$(a 'grep -c "\] ready" /tmp/rb-start.log')" = 1 ] && { echo "BACK in RobustBoot after $(($(date +%s) - t)) s"; exit 2; }
done
echo "no answer"; exit 1
