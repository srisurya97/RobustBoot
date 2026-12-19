#!/rb/bin/busybox sh
# The kernel's uevent helper (/proc/sys/kernel/hotplug), and rb-init.sh's coldplug: Android-style links for block
# devices, which the scripts and zip installers use. devtmpfs makes the nodes (/dev/mmcblk0p20); this adds
#   /dev/block/<name>               every block device (partitions, dm-N, loop, SD card, USB drives)
#   /dev/block/by-name/<GPT name>   the partitions of the phone's own disk (DISK in device.env), as Android has them
# Also answers drivers' firmware requests (SUBSYSTEM=firmware).
# Environment from the kernel: ACTION, SUBSYSTEM, DEVNAME, PARTNAME (block); DEVPATH, FIRMWARE (firmware).
B=/rb/bin/busybox
# Firmware a driver asks for that the kernel did not find itself (firmware_class.path): give it from the usual
# folders, or say "none" at once. Without an answer the driver waits 60 s (Android's ueventd answers these).
if [ "$SUBSYSTEM" = firmware ] && [ "$ACTION" = add ] && [ -n "$FIRMWARE" ]; then
    d=/sys$DEVPATH
    for dir in /system/etc/firmware /vendor/firmware /vendor/firmware_mnt/image /firmware/image /lib/firmware; do
        if [ -f "$dir/$FIRMWARE" ]; then
            echo 1 > $d/loading; $B cat "$dir/$FIRMWARE" > $d/data; echo 0 > $d/loading; exit 0
        fi
    done
    echo -1 > $d/loading
    exit 0
fi
[ "$SUBSYSTEM" = block ] || exit 0
n=${DEVNAME##*/}; [ -n "$n" ] || exit 0
disk=$(cat /rb/disk 2>/dev/null)
case $ACTION in
add|change)
    [ -e /dev/block/$n ] || $B ln -sf /dev/$DEVNAME /dev/block/$n
    if [ -n "$PARTNAME" ] && [ -n "$disk" ] && [ "${n#${disk}p}" != "$n" ]; then
        $B ln -sf /dev/block/$n "/dev/block/by-name/$PARTNAME"
        # a new partition of the phone's own disk is writable until classed: the kernel write guard for it
        # (not during rb-init.sh's coldplug: it applies the guard to all of them once)
        [ -z "$RB_COLDPLUG" ] && [ -x /system/bin/rb-part-class.sh ] && $B sh /system/bin/rb-part-class.sh --apply "$PARTNAME" >/dev/null 2>&1
    fi ;;
remove)
    for l in /dev/block/by-name/*; do [ "$($B readlink "$l")" = /dev/block/$n ] && $B rm -f "$l"; done
    $B rm -f /dev/block/$n ;;
esac
exit 0
