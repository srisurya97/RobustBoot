#!/usr/bin/env bash
# start.sh <image>: the image as a system in RobustBoot's boot menu (item "santoni-linux"), and started from there, over adb.
# It comes back by itself (README.md). What it writes on the phone: its own folder with the boot items in /cache.
#   ANDROID_SERIAL=<serial> ./start.sh ../../../../../build/santoni.img [keep]      keep: tell it to stay once it is reached
set -uo pipefail
IMG=${1:?boot image}; : "${ANDROID_SERIAL:?which phone}"
nap() { perl -e 'select undef,undef,undef,shift' "$1"; }
# adb servers on this computer: its usual one, or a second one at 5099 when that has lost the phone
a() { perl -e 'alarm shift; exec @ARGV' 25 adb shell "$@" 2>/dev/null | tr -d '\r'; }
find_it() { local p; for p in ${ANDROID_ADB_SERVER_PORT:-} 5037 5099; do export ANDROID_ADB_SERVER_PORT=$p; [ "$(a echo y)" = y ] && return 0; done; return 1; }
find_it
[ -n "$(a 'getprop ro.robustboot.build')" ] || { echo "RobustBoot does not answer"; exit 1; }
for q in $(seq 1 30); do [ -z "$(a '[ -L /tmp/rb-op.lock ] && echo b')" ] && break; [ $q = 30 ] && { echo "a job is running"; exit 1; }; nap 2; done
I=/cache/robustboot/items/santoni-linux
a "mkdir -p $I"; for q in 1 2 3; do adb push "$IMG" $I/boot.img >/dev/null && break; [ $q = 3 ] && exit 1; nap 3; done
h=$(shasum -a 256 "$IMG" | cut -d' ' -f1); [ "$(a "sha256sum $I/boot.img | cut -d' ' -f1")" = "$h" ] || { echo "the copy differs"; exit 1; }
a "{ echo 'name=Linux 7.4'; echo kind=linux; echo kernel=$(cat "$(dirname "$0")/../../../../../build/kernel-dist/xiaomi/mi8937/santoni-7.4/version.txt" 2>/dev/null); echo 'where=runs in RAM, returns after 5 minutes'; echo auto=no; echo sha256=$h; } > $I/item; sync"
b=$(a cat /proc/sys/kernel/random/boot_id); a "sh /system/bin/rb-kexec-boot.sh $I/boot.img; tail -1 /tmp/rb-boot.status"
t=$(date +%s)
while [ $(($(date +%s) - t)) -lt 420 ]; do
    nap 2; find_it || continue; n=$(a cat /proc/sys/kernel/random/boot_id); [ ${#n} = 36 ] && [ "$n" != "$b" ] || continue
    if a 'cat /proc/version' | grep -q -- "-santoni"; then [ "${2:-}" = keep ] && a 'touch /run/stay'; echo "RUNS after $(($(date +%s) - t)) s: $(a uname -r)"; exit 0; fi
    [ -z "$(a 'ls /cache/robustboot/start-next 2>/dev/null')" ] && [ "$(a 'grep -c "\] ready" /tmp/rb-start.log')" = 1 ] && { echo "BACK in RobustBoot after $(($(date +%s) - t)) s"; exit 2; }
done
echo "no answer"; exit 1
