#!/rb/bin/busybox sh
# The kernel's uevent helper (/proc/sys/kernel/hotplug), and rb-init.sh's coldplug: Android-style links for block
# devices, which the scripts and zip installers use. devtmpfs makes the nodes (/dev/mmcblk0p20); this adds
#   /dev/block/<name>               every block device (partitions, dm-N, loop, SD card, USB drives)
#   /dev/block/by-name/<GPT name>   the partitions of the phone's own disk (DISK in device.env), as Android has them
# Environment from the kernel: ACTION, SUBSYSTEM, DEVNAME, PARTNAME.
[ "$SUBSYSTEM" = block ] || exit 0
B=/rb/bin/busybox
n=${DEVNAME##*/}; [ -n "$n" ] || exit 0
disk=$(cat /rb/disk 2>/dev/null)
case $ACTION in
add|change)
    [ -e /dev/block/$n ] || $B ln -sf /dev/$DEVNAME /dev/block/$n
    if [ -n "$PARTNAME" ] && [ -n "$disk" ] && [ "${n#${disk}p}" != "$n" ]; then
        $B ln -sf /dev/block/$n "/dev/block/by-name/$PARTNAME"
    fi ;;
remove)
    for l in /dev/block/by-name/*; do [ "$($B readlink "$l")" = /dev/block/$n ] && $B rm -f "$l"; done
    $B rm -f /dev/block/$n ;;
esac
exit 0
