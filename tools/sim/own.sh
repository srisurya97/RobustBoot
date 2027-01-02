#!/bin/bash
# A real Android zip (SIM_ROM=<zip> tools/sim/run.sh <image> <vendor/codename> own) into the phone's own partitions, over an Android
# with a super partition in "system": the way for a phone whose partition table has no free entry. Maker's sizes.
eval "$(sed -n '/^R=/,/^cp \$R\/rb\/devices/p' "$(dirname "$0")/ops.sh" | sed -e 's/truncate -s 1700M disk/truncate -s 16G disk/' \
    -e 's/truncate -s 400M card/truncate -s 3G card/' -e 's/cust) echo 100/cust) echo 832/; s/system) echo 200/system) echo 3072/; s/userdata) echo 600/userdata) echo 4096/')"
ln -sf $L /dev/block/$b
SD=$(sed -n 's/^STORAGE_SD=//p' $R/rb/device.env | tr -d '"'); mkfs.ext4 -q $C; mkdir -p $R$SD; mount $C $R$SD; cp /rom.zip $R$SD/rom.zip
python3 - /dev/block/by-name/boot "$(cat $R/rb/own-cmdline.txt) rb.slot=boot" <<'P'   # RobustBoot in boot, as on a phone with a boot menu
import struct, sys
pad = lambda x: x + b'\0' * (-len(x) % 2048)
b = pad(struct.pack('<8s10I16s512s32s1024s', b'ANDROID!', 4096, 0, 2048, 0, 0, 0, 0, 2048, 0, 0, b'', sys.argv[2].encode(), b'', b'')) + b'K' * 4096 + b'R' * 2048
open(sys.argv[1], 'r+b').write(b)
P
cat > $R/tmp/t.sh <<'T'
export PATH=/rb/bin:/system/bin RB_TEST=1; D="sh /system/bin/rb-do.sh"; BY=/dev/block/by-name; Z=$SD/rom.zip; IT=/cache/robustboot/items
t() { n=$1; shift; rm -f /tmp/rb-op.status /tmp/rb-op.lock; if "$@" >/tmp/out 2>&1; then r=0; else r=1; fi; if [ "$WANT" = no ]; then [ $r = 1 ] && r=0 || r=1; fi; [ $r = 0 ] && echo "ok    $n: $(tail -1 /tmp/rb-op.status | cut -c1-260)" || { echo "FAIL  $n"; tail -5 /tmp/rb-op.status /tmp/out; }; }
c() { if eval "$2" >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; fi; }
[ -e /dev/__properties__ ] || rb-props init /default.prop /prop.default >/dev/null 2>&1; setprop ro.product.device $DEVN; setprop ro.build.product $DEVN
sh /system/bin/rb-part-class.sh --apply; $D format cache ext4 >/dev/null 2>&1; mkdir -p /cache; mount $BY/cache /cache; mkdir -p $IT
$D format userdata f2fs-android >/dev/null 2>&1; printf 'gDla' | dd of=$BY/system bs=4096 seek=1 conv=notrunc 2>/dev/null   # an old super's mark
part() { for p in $(ls $BY); do case $p in cache|system|cust|userdata|oem) ;; boot) echo "$p $(head -c 8192 $BY/$p | sha256sum)";; *) echo "$p $(sha256sum < $BY/$p)";; esac; done; }
part > /tmp/was
if [ -n "$(. /system/bin/rb-img.sh; BB=/rb/bin/busybox; zip_other_device $Z)" ]; then WANT=no t "made for another name: refused before anything" $D install $Z; fi
export RB_AS_DEVICE=1 RB_FORMAT=userdata:f2fs-android RB_KEEP_BOOT=1 RB_ITEM_NAME="Own Android"
t "install it into the phone's own partitions" $D install $Z; grep -v "^watch\|^progress" /tmp/rb-op.status | cut -c1-240 | sed 's/^/    /'
part > /tmp/is; c "boot, recovery and every other partition as before" 'cmp /tmp/was /tmp/is'; diff /tmp/was /tmp/is
cat $IT/*/item; c "it is in the boot menu, with its boot image" '[ -s $IT/own-android/boot.img ] && grep -q "^kind=android" $IT/own-android/item'
mkdir -p /tmp/m; for x in "system erofs" "system ext4"; do set -- $x; mount -t $2 -o ro $BY/$1 /tmp/m 2>/dev/null && break; done; c "its system opens" '[ -d /tmp/m/system/bin ] || [ -d /tmp/m/bin ]'; umount /tmp/m
mount -t ext4 -o ro,noload $BY/cust /tmp/m; c "its vendor opens" '[ -d /tmp/m/etc ]'; ls /tmp/m/firmware | grep -i goodix; cat /tmp/m/etc/fstab.* | grep -v "^#"; umount /tmp/m
export RB_ITEM_ID=own-android RB_ITEM_NAME="New Android"; echo x > /tmp/x; printf 'name=Old\nkind=android\nkernel=1\nwhere=x\nuses=%s\nsha256=\n' "$(sed -n 's/^uses=//p' $IT/own-android/item)" > $IT/own-android/item; dd if=/dev/zero of=$IT/own-android/boot.img bs=1 count=4 seek=3000 conv=notrunc 2>/dev/null
t "once more, over the system that is there" $D install $Z; grep -v "^watch\|^progress" /tmp/rb-op.status | cut -c1-200 | sed 's/^/    /'; cat $IT/*/item
part > /tmp/is; c "  the other partitions as before, one entry, the zip's boot image" 'cmp /tmp/was /tmp/is && [ "$(ls $IT | wc -l)" = 1 ] && [ "$(unzip -p $Z boot.img | head -c $(stat -c %s $IT/own-android/boot.img) | sha256sum)" = "$(sha256sum < $IT/own-android/boot.img)" ]'
blkid $BY/system $BY/cust $BY/userdata $BY/oem
T
CARD=/dev/$(basename $C) RBDISK=$b SD=$SD DEVN=$SIM_DEVICE timeout 1500 chroot $R /rb/bin/busybox sh /tmp/t.sh
umount $R$SD $R/cache 2>/dev/null; losetup -d $L $C 2>/dev/null; exit 0
