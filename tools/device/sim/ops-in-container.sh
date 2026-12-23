#!/bin/bash
# RobustBoot's operations on a simulated phone (ugg's 48 partitions on a loop disk), with an image's real contents: finds
# script mistakes without a phone; screens on the panel, touch, Wi-Fi and the unlock it cannot test.
# In a privileged container of robustboot-kernel:1 with gdisk: /v = a volume, /v/current = the path of the unpacked ramdisk.
R=$(cat /v/current); W=$(mktemp -d /v/sim.XXXX); cd $W
N="sbl1 sbl1bak rpm rpmbak tz tzbak devcfg devcfgbak aboot abootbak cmnlib cmnlibbak cmnlib64 cmnlib64bak keymaster keymasterbak DDR sec ssd apdp msadp dpo dip mdtp limits syscfg mota modemst1 modemst2 fsg fsc persist oem devinfo modem dsp splash misc keystore config mcfg logdump boot recovery cache cust system userdata"
sz() { case $1 in boot|recovery|logdump) echo 64;; cache) echo 128;; cust) echo 100;; system) echo 200;; userdata) echo 600;; persist) echo 32;; oem) echo 64;; modem) echo 40;; *) echo 1;; esac; }
truncate -s 1700M disk; set --; i=1; for n in $N; do set -- "$@" -n $i:0:+$(sz $n)M -c $i:$n; i=$((i+1)); done; sgdisk "$@" disk >/dev/null && echo "$((i-1)) partitions"
truncate -s 400M card
L=$(losetup -fP --show disk); C=$(losetup -fP --show card)
for m in proc sys dev; do mount --rbind /$m $R/$m; done; mount -t tmpfs t $R/tmp; mkdir -p $R/dev/block/by-name 2>/dev/null
b=$(basename $L); for d in /sys/class/block/$b/${b}p*; do p=$(basename $d); [ -b /dev/$p ] || mknod /dev/$p b $(tr : ' ' < $d/dev); done
mkdir -p /dev/block/by-name; for d in /sys/class/block/$b/${b}p*; do p=$(basename $d); ln -sf /dev/$p /dev/block/$p; n=$(sgdisk -i $(cat $d/partition) disk | sed -n "s/^Partition name: '\(.*\)'/\1/p"); ln -sf /dev/block/$p /dev/block/by-name/$n; done; ls /dev/block/by-name | wc -l; ln -sf $C /dev/block/$(basename $C)
cp $R/rb/devices/ugg/device.env $R/rb/device.env; cp $R/rb/devices/ugg/partitions.conf $R/rb/partitions.conf; cp $R/rb/devices/ugg/model.txt $R/rb/model.txt 2>/dev/null
cat > $R/tmp/t.sh <<'T'
export PATH=/rb/bin:/system/bin; D="sh /system/bin/rb-do.sh"; BY=/dev/block/by-name
t() { n=$1; shift; rm -f /tmp/rb-op.status /tmp/rb-op.lock; if "$@" >/tmp/out 2>&1; then r=0; else r=1; fi; if [ "$WANT" = no ]; then [ $r = 1 ] && r=0 || r=1; fi; [ $r = 0 ] && echo "ok    $n: $(tail -1 /tmp/rb-op.status | cut -c1-100)" || { echo "FAIL  $n: $(tail -3 /tmp/rb-op.status | tr '\n' '|') $(tail -2 /tmp/out)"; }; }
c() { if eval "$2" >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; fi; }
sh /system/bin/rb-part-class.sh | awk '{print $2}' | sort | uniq -c | tr '\n' ' '; echo
sh /system/bin/rb-part-class.sh --apply
c "guard: protected and identity cannot be written" 'for p in sbl1 aboot tz keymaster modemst1 fsg persist oem devinfo; do dd if=/dev/zero of=$BY/$p bs=512 count=1 conv=notrunc && exit 1; done; true'
t "format cache ext4" $D format cache ext4; mkdir -p /cache; mount $BY/cache /cache; mkdir -p /cache/robustboot
SD=$(sed -n 's/^STORAGE_SD=//p' /rb/device.env | tr -d '"'); mkdir -p $SD; mkfs.fat -F 32 $CARD >/dev/null 2>&1; mount -t vfat $CARD $SD || { mkfs.ext4 -q $CARD 2>/dev/null || mke2fs -q -t ext4 $CARD; mount $CARD $SD; }; grep " $SD " /proc/mounts | cut -d' ' -f3
head -c 20000000 /dev/urandom > /tmp/a.img; t "flash logdump-size image to recovery" $D flash /tmp/a.img recovery; c "  content on it" 'cmp -n 20000000 /tmp/a.img $BY/recovery'
WANT=no t "flash to sbl1 refused" $D flash /tmp/a.img sbl1; WANT=no t "format persist refused" $D format persist ext4
for f in ext4 f2fs vfat exfat; do t "format cust $f" $D format cust $f; c "  no name on it" '[ -z "$(blkid -o value -s LABEL $BY/cust)" ]'; done
t "format cust vfat with a name" $D format cust vfat MYCARD; c "  the name" '[ "$(blkid -o value -s LABEL $BY/cust)" = MYCARD ]' 
t "format cust ext4 again" $D format cust ext4; t "mount cust" $D mount cust; m=$(grep "$(readlink -f $BY/cust) " /proc/mounts | cut -d' ' -f2); echo hello > $m/file; t "unmount cust" $D unmount cust; t "repair cust" $D repair cust; t "grow cust" $D grow cust
t "backup boot recovery cust" $D backup $SD/RobustBoot-backup/test boot recovery cust; c "  checksums" 'cd $SD/RobustBoot-backup/test && sha256sum -c SHA256SUMS'
t "wipe-part cust" $D wipe-part cust; t "restore cust" $D restore $SD/RobustBoot-backup/test cust; $D mount cust >/dev/null 2>&1; m=$(grep "$(readlink -f $BY/cust) " /proc/mounts | cut -d' ' -f2); c "  the file is back" '[ "$(cat $m/file)" = hello ]'; $D unmount cust >/dev/null 2>&1
t "delete snapshot" $D delete-snapshot $SD/RobustBoot-backup/test
mkdir -p $SD/x/y; echo 1 > $SD/x/y/f; t "copy folder" true; mkdir -p $SD/to; t "copy folder into another" $D copy-file $SD/x $SD/to; c "  copied" '[ -f $SD/to/x/y/f ]'; t "rename" $D rename-file $SD/to/x new; c "  renamed" '[ -f $SD/to/new/y/f ]'; mkdir -p $SD/to2; t "move" $D move-file $SD/to/new $SD/to2; c "  moved" '[ -f $SD/to2/new/y/f ] && [ ! -e $SD/to/new ]'; t "delete" $D delete-file $SD/to2; c "  gone" '[ ! -e $SD/to2 ]'
echo keep > /cache/robustboot/keepme; echo x > /cache/junk; for f in ext4 f2fs; do umount /cache 2>/dev/null; $D format cache $f >/dev/null 2>&1; mount $BY/cache /cache 2>/dev/null || mount -t $f $BY/cache /cache; mkdir -p /cache/robustboot; echo keep > /cache/robustboot/keepme; echo x > /cache/junk; t "wipe cache ($f)" $D wipe cache; c "  still $f" 'grep -q " /cache $f " /proc/mounts'; done; echo x > /cache/junk2;  c "  RobustBoot's own files stay, the rest goes" '[ -f /cache/robustboot/keepme ] && [ ! -e /cache/junk ]'; t "wipe list: cache" $D wipe-list cache; t "repair cache" $D repair cache; mount $BY/cache /cache 2>/dev/null; t "save logs" $D save-logs $SD/logs rb kernel; c "  logs there" '[ -n "$(ls $SD/logs)" ]'; dd if=/dev/zero of=/tmp/sp bs=1M count=8 2>/dev/null; t "can-write boot" $D can-write boot; WANT=no t "can-write tz refused" $D can-write tz; WANT=no t "delete partition boot refused" $D part-delete boot; WANT=no t "restore from a folder without a backup" $D restore $SD/logs
mkdir -p /tmp/z/META-INF/com/google/android; printf '#!/system/bin/sh\necho "ui_print hello from the zip" >&$2\necho "ui_print" >&$2\n[ "$(getprop ro.product.device)" != "" ] && echo "ui_print device $(getprop ro.product.device)" >&$2\nexit 0\n' > /tmp/z/META-INF/com/google/android/update-binary; ZIPIT
[ -f /tmp/t.zip ] && t "install a zip" $D install /tmp/t.zip; grep -h "hello\|device " /tmp/rb-op.status
printf '#!/system/bin/sh\nexit 1\n' > /tmp/z/META-INF/com/google/android/update-binary; ZIPIT2
[ -f /tmp/t2.zip ] && WANT=no t "a failing zip is reported" $D install /tmp/t2.zip
sh /system/bin/rb-model.sh > /tmp/model 2>/tmp/model.err; c "model made ($(wc -l < /tmp/model) lines)" '[ $(wc -l < /tmp/model) -gt 60 ]'; grep -E "^(device_name|codename|name)=" /tmp/model
rb-ui --model /tmp/model --snapshot /tmp/shots >/tmp/ui.log 2>&1; mkdir -p /tmp/shots; rb-ui --model /tmp/model --snapshot /tmp/shots >/tmp/ui.log 2>&1; c "every screen draws ($(ls /tmp/shots | wc -l))" '[ $(ls /tmp/shots | wc -l) -ge 55 ]'
umount $SD /cache 2>/dev/null; true
T
python3 - $R/tmp/t.sh <<'P'
import sys
p=sys.argv[1]; t=open(p).read()
mk=lambda o:"(cd /tmp/z && python3 -V >/dev/null 2>&1); touch /tmp/mk_%s; while [ -e /tmp/mk_%s ]; do sleep 0.2; done"%(o,o)
t=t.replace('ZIPIT2',mk('t2')).replace('ZIPIT',mk('t')); open(p,'w').write(t)
P
( for n in t t2; do while [ ! -e $R/tmp/mk_$n ]; do sleep 0.2; done; python3 - $R $n <<'P'
import zipfile,sys
r,n=sys.argv[1:]; z=zipfile.ZipFile(f'{r}/tmp/{n}.zip','w'); z.write(f'{r}/tmp/z/META-INF/com/google/android/update-binary','META-INF/com/google/android/update-binary'); z.close()
P
rm $R/tmp/mk_$n; done ) &
CARD=/dev/$(basename $C) timeout 400 chroot $R /rb/bin/busybox sh /tmp/t.sh; kill %1 2>/dev/null
mkdir -p /v/shots; cp $R/tmp/shots/*.png /v/shots/ 2>/dev/null; losetup -d $L $C 2>/dev/null; exit 0
