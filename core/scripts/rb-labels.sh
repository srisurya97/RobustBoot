#!/system/bin/sh
# Several Androids share the persist partition, and each gives its files its own security labels. An Android skips a
# folder that carries its note "labelled by these rules" (an attribute with their checksum), also when another Android
# has labelled it anew since: its modem then cannot read its files and the phone restarts within a minute. So before an
# other Android than last time starts, the notes are taken off, and it labels the folders again as at its first start.
# Nothing else on the partition is written: no file, no label.
#   rb-labels.sh <the boot image of a boot menu entry>     run by rb-kexec-boot.sh; says one line, or nothing
BB=/rb/bin/busybox
BYNAME=$(sed -n 's/^BYNAME=//p' /rb/device.env 2>/dev/null); BYNAME=${BYNAME:-/dev/block/by-name}
LAST=/cache/robustboot/labels-of
NOTES="security.restorecon_last security.sehash"   # up to Android 9, and since Android 10
i=$(dirname "$1")/item; p=$BYNAME/persist; m=/tmp/rb-labels
[ "$(sed -n 's/^kind=//p' "$i" 2>/dev/null)" = android ] && [ -b "$p" ] || exit 0
now="$(basename "$(dirname "$1")") $(sed -n 's/^sha256=//p' "$i")"
[ "$(cat $LAST 2>/dev/null)" != "$now" ] || exit 0
note() { echo "labels note: $*, the shared labels stay as they are"; exit 0; }   # never a reason not to start
d=$(readlink -f "$p")
for x in "$p" "$d"; do ! grep -q "^$x " /proc/mounts || note "persist is in use"; done
$BB mkdir -p $m
end() { $BB umount $m 2>/dev/null; $BB blockdev --setro "$d" 2>/dev/null; $BB rmdir $m 2>/dev/null; }
trap end EXIT
$BB blockdev --setrw "$d" 2>/dev/null && $BB mount -t ext4 -o rw,nosuid,nodev,noexec,noatime "$d" $m 2>/dev/null || note "persist does not open"
for a in $NOTES; do $BB find $m -xdev -type d -exec $BB setfattr -x $a {} \; 2>/dev/null; done
left=$(for a in $NOTES; do $BB find $m -xdev -type d -exec $BB getfattr -n $a {} \; 2>/dev/null; done | grep -ac '^security')
$BB umount $m || note "persist does not close"
[ "$left" = 0 ] || note "$left notes could not be removed"
echo "$now" > $LAST.new && $BB mv $LAST.new $LAST
echo "labels another Android than last time: it sets the shared labels again"
