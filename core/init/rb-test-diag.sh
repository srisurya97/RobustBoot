#!/rb/bin/busybox sh
# Test builds only (tools/host/make-image.sh RB_TEST_DEADMAN=<s>): for an unattended RAM test with nobody at the
# phone. Records how USB comes up, tries the usual fixes one after another, and at the deadline (unless
# /tmp/rb-test-keep exists, made over adb) saves everything to /cache/robustboot/test-logs/<boot>/ and restarts
# into recovery, where the regular RobustBoot reads it back.
B=/rb/bin/busybox
L=/tmp/rb-test-diag.log
t() { echo "[$($B cut -d' ' -f1 /proc/uptime)] $*" >> $L; }
udc() { for u in /sys/class/udc/*; do echo "$($B basename $u) state=$(cat $u/state 2>/dev/null) speed=$(cat $u/current_speed 2>/dev/null)"; done; }
O=/sys/kernel/debug/msm_otg
snap() {
    t "$1: $(udc | $B tr '\n' ' ') gadget UDC=$(cat $G/UDC 2>/dev/null) otg=$(cat $O/otg_state 2>/dev/null) usb.online=$(cat /sys/class/power_supply/usb/online 2>/dev/null) adbd=$($B pidof adbd)"
}
ok() { udc | grep -q "state=configured"; }
G=/config/usb_gadget/g1   # rb-adbd.sh's gadget
i=0; while [ ! -f $G/UDC ] && [ $i -lt 100 ]; do $B sleep 0.1; i=$((i + 1)); done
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
try rebind_late "sleep 10; echo '' > $G/UDC; sleep 2; echo $U > $G/UDC"
ok || t "nothing worked"
$B sleep "$(( $(cat /rb/test-deadman) - $($B cut -d. -f1 /proc/uptime) ))" 2>/dev/null
[ -e /tmp/rb-test-keep ] && { t "kept over adb"; exit 0; }
D=/cache/robustboot/test-logs/$($B date +%Y%m%d-%H%M%S 2>/dev/null || echo last)
if grep -q " /cache " /proc/mounts || { $B mkdir -p /cache && $B mount /dev/block/by-name/cache /cache; }; then
    $B mkdir -p $D
    $B cp /tmp/*.log /tmp/*.status "$D/" 2>/dev/null
    $B dmesg > $D/dmesg.txt
    $B cp $O/dbg_buff $D/otg-dbg_buff.txt 2>/dev/null
    { udc; echo "otg_state=$(cat $O/otg_state 2>/dev/null) bus_voting=$(cat $O/bus_voting 2>/dev/null)"
      for f in $G/UDC $G/idVendor $G/idProduct $G/bcdUSB $G/configs/b.1/MaxPower $G/os_desc/use; do echo "$f=$(cat $f 2>/dev/null)"; done
      for f in /sys/devices/platform/soc/78db000.usb/*; do [ -f $f ] && echo "$f=$(cat $f 2>/dev/null)"; done
      $B ls -l $G/configs/*/; cat /proc/mounts; $B ps; cat /sys/class/power_supply/usb/uevent
      } > $D/state.txt 2>&1
    $B sync
fi
echo "test deadman: logs in $D, restarting into recovery" > /dev/kmsg
/rb/bin/rb-reboot recovery
