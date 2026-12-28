#!/bin/sh
# smoke.sh: the connected phone runs RobustBoot, and everything that depends on the kernel works. Only looks: it writes
# nothing but files in /tmp. Run it before a change goes to main:
#   tools/host/build.sh mainline && fastboot boot ../build/family/robustboot-<family>-mainline-dev.img; tools/device/smoke.sh
# Skipped, not failed: Wi-Fi without a network nearby, /data when it is opened by hand (rb.unlock=manual).
T=$(mktemp); trap 'rm -f "$T"' EXIT
cat > "$T" <<'PHONE'
. /rb/device.env; . /system/bin/rb-kernel.sh
bad=0; ok() { echo "ok    $*"; }; ko() { echo "FAIL  $*"; bad=$((bad + 1)); }; skip() { echo "skip  $*"; }
t() { if eval "$2" >/dev/null 2>&1; then ok "$1"; else ko "$1"; fi; }
echo "kernel $(uname -r), RobustBoot $(getprop ro.robustboot.build), up $(cut -d. -f1 /proc/uptime) s"
i=0; while [ -e /tmp/rb-unlocking ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
t "init finished" "grep -q 'init done' /tmp/rb-init.log"
t "partition links ($(ls /dev/block/by-name | wc -l))" "[ -e /dev/block/by-name/boot ] && [ -e /dev/block/by-name/recovery ]"
t "write guard: sbl1, modemst1 and persist read-only" "for p in sbl1 modemst1 persist; do [ \$(blockdev --getro /dev/block/by-name/\$p) = 1 ] || exit 1; done"
t "/cache mounted" "grep -q ' /cache ' /proc/mounts"
[ -e /dev/block/mmcblk1 ] && t "SD card mounted" "grep -q mmcblk1 /proc/mounts" || skip "no SD card"
if [ -n "$(rb-lp dump /dev/block/by-name/$SUPER_METADATA_PART 2>/dev/null | grep "^part ")" ]; then [ -z "$SUPER_METADATA_PART" ] || t "super's partitions" "[ -e /dev/block/mapper/system ] || [ -e /dev/block/mapper/system_a ]"
else skip "super holds no system"; fi
t "screens running" "pidof rb-ui"
t "framebuffer" "[ -c /dev/graphics/fb0 ]"
t "touchscreen" "! grep -q 'no touch' /tmp/rb-ui.log && grep -q 'touch /dev/input' /tmp/rb-ui.log"
t "no text console on the screen" "! grep -l 'frame buffer' /sys/class/vtconsole/*/name | sed 's/name/bind/' | xargs cat | grep -q 1"
t "backlight" "ls /sys/class/backlight/*/brightness /sys/class/leds/lcd-backlight/brightness | grep -q ."
b=$(cat $(k_battery)/capacity 2>/dev/null); t "battery ($b %)" "[ ${b:-0} -gt 0 ] && [ ${b:-0} -le 100 ]"
t "the status bar's battery file" "[ -r \$(sed -n 's/^battery_file=//p' /tmp/rb-model.txt) ]"
sh /system/bin/rb-cores.sh all; t "all CPU cores ($(cat /sys/devices/system/cpu/online))" "[ \$(cat /sys/devices/system/cpu/online) = 0-7 ] || ! [ -e /sys/devices/system/cpu/cpu7 ]"
for c in /sys/devices/system/cpu/cpufreq/policy*; do
    n=$(cut -d' ' -f1 $c/related_cpus)
    s=$( { /rb/bin/busybox time /rb/bin/busybox taskset $(printf %x $((1 << n))) /rb/bin/busybox awk 'BEGIN{for(i=0;i<300000;i++)x+=i}'; } 2>&1 | sed -n 's/^real.*m *\([0-9]*\)\..*/\1/p')
    t "CPU $n at full speed ($s s)" "[ ${s:-99} -lt 4 ]"
done
sh /system/bin/rb-cores.sh low
t "USB link" "grep -q configured /sys/class/udc/*/state"
t "log for the next start (ramoops)" "[ -d /sys/module/ramoops ] && ls /sys/fs/pstore"
w=$(cat /tmp/rb-wifi.state 2>/dev/null)
case $w in connected*) ok "Wi-Fi: connected" ;; on|connecting*|nojoin*) skip "Wi-Fi: the chip runs, no network joined" ;; off|"") skip "Wi-Fi is off" ;; *) ko "Wi-Fi: $w" ;; esac
m=$(k_unlock_mode)
if [ ! -e /dev/block/by-name/userdata ]; then skip "/data: this phone has no userdata partition (deleted)"
elif [ $m = manual ]; then skip "/data: opened by hand in this image"
else
    t "/data unlocked" "grep -q ' /data ' /proc/mounts && [ ! -s /tmp/rb-data-locked ] && ls /data/media/0"
    [ $m = ro ] && [ ! -e /tmp/rb-data-plain ] && t "/data read-only" "grep -q ' /data [^ ]* ro,' /proc/mounts && ! touch /data/rb-smoke"
fi
n=$(dmesg | grep -v audit | grep -cE "BUG:|Oops|Unable to handle|Kernel panic|blocked for more than"); t "no kernel fault in the log" "[ $n = 0 ]"
echo "== $bad failed"; exit $bad
PHONE
adb push "$T" /tmp/smoke.sh >/dev/null || exit 1
adb shell 'sh /tmp/smoke.sh; r=$?; rm -f /tmp/smoke.sh; exit $r'
