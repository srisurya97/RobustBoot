#!/usr/bin/env bash
# start-count.sh <boot item> <times>: starts a system from recovery the way the menu does, and counts the attempts its kernel
# needed. "Android came up" is not enough: a kernel that crashes early restarts the phone, which then tries again by itself.
# The count comes from the kernel logs RobustBoot keeps (/cache/robustboot/kernel-logs). The system needs adb switched on.
#   ANDROID_SERIAL=<serial> tools/device/start-count.sh <id in /cache/robustboot/items> 5
set -uo pipefail
ITEM=${1:?boot item} N=${2:-3}; : "${ANDROID_SERIAL:?which phone}"; good=0
a() { perl -e 'alarm shift; exec @ARGV' 15 adb shell "$@" 2>/dev/null | tr -d '\r'; }
recovery() {
    local b0 i; b0=$(a cat /proc/sys/kernel/random/boot_id); [ ${#b0} = 36 ] || return 1
    adb reboot recovery
    for i in $(seq 1 90); do sleep 2; [ "$(a '[ "$(cat /proc/sys/kernel/random/boot_id)" != '"$b0"' ] && grep -q "\] ready" /tmp/rb-start.log && [ ! -e /tmp/rb-unlocking ] && [ ! -L /tmp/rb-op.lock ] && echo go')" = go ] && return 0; done
    return 1
}
logs() { a 'ls /cache/robustboot/kernel-logs' | grep -v unknown | sort; }   # "unknown": RobustBoot's own
a 'pidof rb-ui' | grep -q '[0-9]' || recovery || { echo "no RobustBoot"; exit 1; }
for n in $(seq 1 "$N"); do
    before=$(logs); t0=$(date +%s)
    a "sh /system/bin/rb-kexec-boot.sh /cache/robustboot/items/$ITEM/boot.img" >/dev/null &
    sleep 15; r="did not come up"
    while [ $(( $(date +%s) - t0 )) -lt 200 ]; do [ "$(a getprop sys.boot_completed)" = 1 ] && { r=up; break; }; sleep 2; done
    s=$(( $(date +%s) - t0 )); sleep 5; recovery || { echo "$n: $r, then no way back (is adb on in the system?)"; exit 1; }
    new=$(comm -13 <(echo "$before") <(logs)); dead=$(echo "$new" | grep -c . ); dead=$((dead - $(echo "$new" | grep -c -e '-restart')))
    echo "$n: $r after ${s} s, failed attempts: $dead"; [ "$r" = up ] && [ $dead = 0 ] && good=$((good + 1))
done
echo "clean starts: $good of $N"; [ $good = "$N" ]
