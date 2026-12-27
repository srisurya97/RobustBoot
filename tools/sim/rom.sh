#!/bin/bash
# A real Android zip without a super partition (SIM_ROM=<zip> tools/sim/run.sh <image> <vendor/codename> rom), installed as
# a new system on a simulated phone whose own cust and userdata are gone, with free space behind its last partition.
# The partitions' sizes come from the zip, as the screens work them out.
eval "$(sed -n '/^R=/,/^cp \$R\/rb\/devices/p' "$(dirname "$0")/ops.sh" | sed -e 's/truncate -s 1700M disk/truncate -s 16G disk/' \
    -e 's/truncate -s 400M card/truncate -s 3G card/' -e 's/ cust system userdata"/ system"/')"
( while [ -d /sys/class/block/$b ]; do for d in /sys/class/block/$b/${b}p*; do p=$(basename $d); [ -e /dev/block/$p ] || ln -sf /dev/$p /dev/block/$p; done; sleep 0.1; done ) &
ln -sf $L /dev/block/$b
SD=$(sed -n 's/^STORAGE_SD=//p' $R/rb/device.env | tr -d '"'); mkfs.ext4 -q $C; mkdir -p $R$SD; mount $C $R$SD; cp /rom.zip $R$SD/rom.zip
cp -r /rom.look $R/tmp/look 2>/dev/null
cat > $R/tmp/t.sh <<'T'
export PATH=/rb/bin:/system/bin; D="sh /system/bin/rb-do.sh"; BY=/dev/block/by-name; Z=$SD/rom.zip; IT=/cache/robustboot/items
t() { n=$1; shift; rm -f /tmp/rb-op.status /tmp/rb-op.lock; if "$@" >/tmp/out 2>&1; then r=0; else r=1; fi; if [ "$WANT" = no ]; then [ $r = 1 ] && r=0 || r=1; fi; [ $r = 0 ] && echo "ok    $n: $(tail -1 /tmp/rb-op.status | cut -c1-260)" || { echo "FAIL  $n: $(tail -3 /tmp/rb-op.status | tr '\n' '|') $(tail -2 /tmp/out)"; tail -30 /tmp/rb-op.log | sed 's/^/    log: /'; }; }
c() { if eval "$2" >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; fi; }
export RB_TEST=1
[ -e /dev/__properties__ ] || rb-props init /default.prop /prop.default >/dev/null 2>&1; setprop ro.product.device $DEVN; setprop ro.build.product $DEVN; echo "phone: $(getprop ro.product.device)"
sh /system/bin/rb-part-class.sh --apply; $D format cache ext4 >/dev/null 2>&1; mkdir -p /cache; mount $BY/cache /cache; mkdir -p $IT
im() { unzip -p $Z $1 | awk 'NR>4 {for (f = 2; f <= NF; f++) if ($f ~ /^[0-9]+,[0-9,]+$/) {n = split($f, a, ","); for (i = 3; i <= n; i += 2) if (a[i] + 0 > m) m = a[i] + 0}} END {printf "%.0f", m * 4096}'; }
s=$(im system.transfer.list); v=$(im vendor.transfer.list); echo "system $s, vendor $v bytes"
part() { for p in $(ls $BY); do case $p in cache) ;; *) echo "$p $(head -c 4194304 $BY/$p | sha256sum)";; esac; done; }
part > /tmp/was
printf 'zip=%s\nitem=rom\nname=ROM\ndisk=%s\nnew=super3 %s none system\nnew=data3 4294967296 f2fs data\nnew=cus3 %s none other\nnew=md3 67108864 ext4 meta\nmap=system super3\nmap=cust cus3\nmode=zip\n' $Z $RBDISK $s $v > /tmp/plan
sed 's/^map=cust.*/map=cust super3/' /tmp/plan > /tmp/bad
c "nothing made for a refused one" '[ ! -e $BY/super3 ]'
. /system/bin/rb-img.sh; BB=/rb/bin/busybox; o=$(zip_other_device $Z | tr '\n' ' '); echo "made for: $o"
if [ -n "$o" ]; then WANT=no t "made for another name: refused before anything" $D install-zip /tmp/plan; c "  no partition made" '[ ! -e $BY/super3 ]'; fi
export RB_AS_DEVICE=1
WANT=no t "two of its partitions into one: refused" $D install-zip /tmp/bad; c "  no partition made" '[ ! -e $BY/super3 ]'
g0=$(getprop ro.product.device)
t "install it as a new system" $D install-zip /tmp/plan; grep -v "^watch\|^progress" /tmp/rb-op.status | cut -c1-240 | sed 's/^/    /'
c "the phone has its own name again" '[ "$(getprop ro.product.device)" = "$g0" ]'
part | grep -v "^super3 \|^data3 \|^cus3 \|^md3 " > /tmp/is; c "no other partition changed" 'cmp /tmp/was /tmp/is'; diff /tmp/was /tmp/is
cat $IT/rom/item
mkdir -p /tmp/m; mount -t ext4 -o ro,noload $BY/cus3 /tmp/m; echo "vendor's fstab:"; cat /tmp/m/etc/fstab.*; grep -n "data3\|md3" /tmp/m/etc/selinux/vendor_file_contexts; umount /tmp/m
cp $IT/rom/boot.img /tmp/item-boot.img
. /system/bin/rb-img.sh; img_plain /tmp/item-boot.img /tmp/plain.img; c "its boot image, plain" '[ -s /tmp/plain.img ] && [ "$(img_bytes /tmp/plain.img)" = "$(stat -c %s /tmp/plain.img)" ]'
sh /system/bin/rb-model.sh > /tmp/model 2>/dev/null; grep rom /tmp/model | head; mkdir -p /tmp/shots; rb-ui --model /tmp/model --snapshot /tmp/shots >/tmp/ui.log 2>&1; ls /tmp/shots | wc -l
T
CARD=/dev/$(basename $C) RBDISK=$b SD=$SD DEVN=$SIM_DEVICE timeout 1500 chroot $R /rb/bin/busybox sh /tmp/t.sh
rm -rf /v/shots /v/rom; mkdir -p /v/shots /v/rom; cp $R/tmp/shots/*.png /v/shots/ 2>/dev/null; cp $R/tmp/item-boot.img $R/tmp/plain.img /v/rom/ 2>/dev/null; cp $R/tmp/rb-op.log /v/rom/
umount $R$SD $R/cache 2>/dev/null; losetup -d $L $C 2>/dev/null; exit 0
