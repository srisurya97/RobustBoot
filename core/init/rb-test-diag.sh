#!/rb/bin/busybox sh
# Test builds only (tools/host/make-image.sh RB_TEST_DEADMAN=<s>): for an unattended RAM test with nobody at the
# phone. Records how USB comes up, tries the usual fixes one after another, and at the deadline (unless
# /tmp/rb-test-keep exists, made over adb) saves everything to /cache/robustboot/test-logs/<boot>/ and restarts
# into recovery, where the regular RobustBoot reads it back.
B=/rb/bin/busybox
L=/tmp/rb-test-diag.log
t() { echo "[$($B cut -d' ' -f1 /proc/uptime)] $*" >> $L; }
udc() { for u in /sys/class/udc/*; do echo "$($B basename $u) state=$(cat $u/state 2>/dev/null) speed=$(cat $u/current_speed 2>/dev/null)"; done; }
snap() {
    t "$1: $(udc | $B tr '\n' ' ') gadget UDC=$(cat /config/usb_gadget/*/UDC 2>/dev/null) usb.present=$(cat /sys/class/power_supply/usb/present 2>/dev/null) usb.type=$(cat /sys/class/power_supply/usb/type 2>/dev/null) adbd=$($B pidof adbd)"
}
ok() { udc | grep -q "state=configured"; }
G=$($B ls -d /config/usb_gadget/* 2>/dev/null | $B head -1)
t "diag start, deadline $(cat /rb/test-deadman) s"
for i in 1 2 3 4 5 6; do snap "wait $i"; ok && break; $B sleep 5; done
U=$($B ls /sys/class/udc | $B head -1)
try() {   # try <name> <command>: run it, wait up to 20 s for the host to configure the gadget
    ok && return 0
    t "try $1"; sh -c "$2" >> $L 2>&1
    for i in 1 2 3 4; do $B sleep 5; snap "  $1 +$((i * 5))s"; ok && { t "WORKED: $1"; return 0; }; done
    return 1
}
try rebind "echo '' > $G/UDC; sleep 1; echo $U > $G/UDC"
try soft_connect "echo disconnect > /sys/class/udc/$U/soft_connect; sleep 1; echo connect > /sys/class/udc/$U/soft_connect"
try otg_peripheral "for m in /sys/kernel/debug/msm_otg/mode /sys/devices/platform/soc/78db000.usb/mode; do [ -e \$m ] && echo peripheral > \$m; done"
try otg_none_peripheral "for m in /sys/kernel/debug/msm_otg/mode; do [ -e \$m ] && { echo none > \$m; sleep 1; echo peripheral > \$m; }; done; echo '' > $G/UDC; sleep 1; echo $U > $G/UDC"
ok || t "nothing worked"
$B sleep "$(( $(cat /rb/test-deadman) - $($B cut -d. -f1 /proc/uptime) ))" 2>/dev/null
[ -e /tmp/rb-test-keep ] && { t "kept over adb"; exit 0; }
D=/cache/robustboot/test-logs/$($B date +%Y%m%d-%H%M%S 2>/dev/null || echo last)
if grep -q " /cache " /proc/mounts || { $B mkdir -p /cache && $B mount /dev/block/by-name/cache /cache; }; then
    $B mkdir -p $D
    $B cp /tmp/*.log /tmp/*.status "$D/" 2>/dev/null
    $B dmesg > $D/dmesg.txt
    { udc; for f in $G/* $G/configs/*/* $G/strings/*/*; do [ -f $f ] && echo "$f=$(cat $f 2>/dev/null)"; done
      $B ls -l $G/configs/*/; cat /proc/mounts; $B ps; cat /sys/class/power_supply/usb/uevent
      $B ls /sys/kernel/debug/msm_otg/ 2>&1; cat /sys/kernel/debug/msm_otg/* 2>/dev/null | $B head -50; } > $D/state.txt 2>&1
    $B sync
fi
echo "test deadman: logs in $D, restarting into recovery" > /dev/kmsg
/rb/bin/rb-reboot recovery
