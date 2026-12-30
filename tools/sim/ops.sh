#!/bin/bash
# RobustBoot's operations on a simulated phone (48 partitions, as on an eMMC phone, on a loop disk), with an image's real contents: finds
# script mistakes without a phone; screens on the panel, touch, Wi-Fi and the unlock it cannot test.
# In a privileged container of robustboot-kernel:1 with gdisk: /v = a volume, /v/current = the path of the unpacked ramdisk.
R=$(cat /v/current); W=$(mktemp -d /v/sim.XXXX); cd $W
N="sbl1 sbl1bak rpm rpmbak tz tzbak devcfg devcfgbak aboot abootbak cmnlib cmnlibbak cmnlib64 cmnlib64bak keymaster keymasterbak DDR sec ssd apdp msadp dpo dip mdtp limits syscfg mota modemst1 modemst2 fsg fsc persist oem devinfo modem dsp splash misc keystore config mcfg logdump boot recovery cache cust system userdata"
sz() { case $1 in boot|recovery|logdump) echo 64;; cache) echo 128;; cust) echo 100;; system) echo 200;; userdata) echo 600;; persist) echo 32;; oem) echo 64;; modem) echo 40;; *) echo 1;; esac; }
truncate -s 1700M disk; set --; i=1; for n in $N; do set -- "$@" -n $i:0:+$(sz $n)M -c $i:$n; i=$((i+1)); done; sgdisk "$@" disk >/dev/null && echo "$((i-1)) partitions"
truncate -s 400M card
mount -t devtmpfs dev /dev
for l in $(losetup -a | grep "/sim\.[^/]*/[a-z]* (deleted)" | cut -d: -f1); do losetup -d $l; done   # left by earlier runs
L=$(losetup -fP --show disk); C=$(losetup -fP --show card); blockdev --setrw $L $C   # the kernel remembers read-only by the device's number
mount --bind $R $R   # a mount of its own, as / is on a phone: the installer's sandbox needs it
for m in proc sys dev; do mount --rbind /$m $R/$m; done; mount -t tmpfs t $R/tmp; mkdir -p $R/dev/block/by-name 2>/dev/null
b=$(basename $L); for d in /sys/class/block/$b/${b}p*; do p=$(basename $d); true; done
rm -rf /dev/block/by-name; mkdir -p /dev/block/by-name; for d in /sys/class/block/$b/${b}p*; do p=$(basename $d); ln -sf /dev/$p /dev/block/$p; n=$(sgdisk -i $(cat $d/partition) disk | sed -n "s/^Partition name: '\(.*\)'/\1/p"); ln -sf /dev/block/$p /dev/block/by-name/$n; done; ls /dev/block/by-name | wc -l; ln -sf $C /dev/block/$(basename $C)
cp $R/rb/devices/$SIM_DEVICE/device.env $R/rb/device.env; cp $R/rb/devices/$SIM_DEVICE/partitions.conf $R/rb/partitions.conf; cp $R/rb/devices/$SIM_DEVICE/model.txt $R/rb/model.txt 2>/dev/null
cat > $R/tmp/t.sh <<'T'
export PATH=/rb/bin:/system/bin; D="sh /system/bin/rb-do.sh"; BY=/dev/block/by-name
t() { n=$1; shift; rm -f /tmp/rb-op.status /tmp/rb-op.lock; if "$@" >/tmp/out 2>&1; then r=0; else r=1; fi; if [ "$WANT" = no ]; then [ $r = 1 ] && r=0 || r=1; fi; [ $r = 0 ] && echo "ok    $n: $(tail -1 /tmp/rb-op.status | cut -c1-100)" || { echo "FAIL  $n: $(tail -3 /tmp/rb-op.status | tr '\n' '|') $(tail -2 /tmp/out)"; }; }
c() { if eval "$2" >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; fi; }
[ "$(getprop ro.product.device)" ] || { [ -e /dev/__properties__ ] || rb-props init /rb/prop.default; setprop ro.product.device thisphone; setprop ro.build.product thisphone; }   # /dev is the machine's: an earlier run may have left them
sh /system/bin/rb-part-class.sh | awk '{print $2}' | sort | uniq -c | tr '\n' ' '; echo
sh /system/bin/rb-part-class.sh --apply
c "guard: protected and identity cannot be written" 'for p in sbl1 aboot tz keymaster modemst1 fsg persist oem devinfo; do dd if=/dev/zero of=$BY/$p bs=512 count=1 conv=notrunc && exit 1; done; true'
t "format cache ext4" $D format cache ext4; mkdir -p /cache; mount $BY/cache /cache; mkdir -p /cache/robustboot
SD=$(sed -n 's/^STORAGE_SD=//p' /rb/device.env | tr -d '"'); mkdir -p $SD; mkfs.fat -F 32 $CARD >/dev/null 2>&1; mount -t vfat $CARD $SD || { mkfs.ext4 -q $CARD 2>/dev/null || mke2fs -q -t ext4 $CARD; mount $CARD $SD; }; grep " $SD " /proc/mounts | cut -d' ' -f3
head -c 20000000 /dev/urandom > /tmp/a.img; t "flash logdump-size image to recovery" $D flash /tmp/a.img recovery; c "  content on it" 'cmp -n 20000000 /tmp/a.img $BY/recovery'
echo /tmp/a.img > /tmp/rb-side.zip; t "an image from the computer" $D flash /tmp/a.img recovery; c "  read into memory first, on the partition, and the computer hears that it worked" 'grep -q "Reading it from the computer" /tmp/rb-op.status && cmp -n 20000000 /tmp/a.img $BY/recovery && [ "$(cat /tmp/rb-side.end)" = 0 ] && [ ! -e /tmp/rb-side.img ]'; rm -f /tmp/rb-side.*
: > /tmp/empty.img; WANT=no t "an empty image file" $D flash /tmp/empty.img cust; WANT=no t "flash to sbl1 refused" $D flash /tmp/a.img sbl1; WANT=no t "format persist refused" $D format persist ext4
for f in ext4 f2fs vfat exfat; do t "format cust $f" $D format cust $f; c "  no name on it" '[ -z "$(blkid -o value -s LABEL $BY/cust)" ]'; done
t "format cust vfat with a name" $D format cust vfat MYCARD; c "  the name" '[ "$(blkid -o value -s LABEL $BY/cust)" = MYCARD ]' 
t "format cust ext4 again" $D format cust ext4; t "mount cust" $D mount cust; m=$(grep "$(readlink -f $BY/cust) " /proc/mounts | cut -d' ' -f2); echo hello > $m/file; t "unmount cust" $D unmount cust; t "repair cust" $D repair cust; t "grow cust" $D grow cust
t "backup boot recovery cust" $D backup $SD/RobustBoot-backup/test boot recovery cust; c "  checksums" 'cd $SD/RobustBoot-backup/test && sha256sum -c SHA256SUMS'
t "wipe-part cust" $D wipe-part cust; t "restore cust" $D restore $SD/RobustBoot-backup/test cust; $D mount cust >/dev/null 2>&1; m=$(grep "$(readlink -f $BY/cust) " /proc/mounts | cut -d' ' -f2); c "  the file is back" '[ "$(cat $m/file)" = hello ]'; $D unmount cust >/dev/null 2>&1
BT=$SD/RobustBoot-backup/test; cs() { sha256sum < $BY/cust | cut -d' ' -f1; }; c0=$(cs)
c "  gunzip gives the partition" '[ "$(cat $BT/cust.img.gz* | gunzip -c | sha256sum | cut -d" " -f1)" = "$(awk "\$3==\"cust\"{print \$1}" $BT/IMAGES)" ]'
cp $BT/cust.img.gz /tmp/keep.gz; printf XXXX | dd of=$BT/cust.img.gz bs=1 seek=200 conv=notrunc 2>/dev/null
WANT=no t "restore of a damaged backup refused" $D restore $BT cust; c "  cust as it was" '[ "$(cs)" = "$c0" ]'; cp /tmp/keep.gz $BT/cust.img.gz; rm -f /tmp/keep.gz
mkdir -p $SD/RobustBoot-backup/old; dd if=$BY/cust of=$SD/RobustBoot-backup/old/cust.img bs=1M 2>/dev/null; (cd $SD/RobustBoot-backup/old && sha256sum cust.img > SHA256SUMS)
dd if=/dev/zero of=$BY/cust bs=1M count=4 conv=notrunc 2>/dev/null; t "restore a 0.5.8 backup (.img)" $D restore $SD/RobustBoot-backup/old cust; c "  cust is back" '[ "$(cs)" = "$c0" ]'; rm -rf $SD/RobustBoot-backup/old
t "backup userdata" $D backup $SD/RobustBoot-backup/ud userdata; c "  its key partition too" 'grep -q oem.img.gz $SD/RobustBoot-backup/ud/SHA256SUMS'
o0=$(sha256sum < $BY/oem); chmod u+w $BY/oem 2>/dev/null; blockdev --setrw $(readlink -f $BY/oem) 2>/dev/null; dd if=/dev/zero of=$BY/oem bs=1M count=1 conv=notrunc 2>/dev/null; t "restore userdata" $D restore $SD/RobustBoot-backup/ud userdata; c "  the key is back with it" '[ "$(sha256sum < $BY/oem)" = "$o0" ]'; $D delete-snapshot $SD/RobustBoot-backup/ud >/dev/null 2>&1
$D mount cust >/dev/null 2>&1; m=$(grep "$(readlink -f $BY/cust) " /proc/mounts | cut -d' ' -f2 | head -1); exec 7> $m/openfile; (while :; do echo x >> $m/busy; sleep 0.05; done) & wr=$!
t "backup a partition being written" $D backup $SD/RobustBoot-backup/live cust; c "  writing goes on after it" 'a=$(stat -c %s $m/busy); sleep 0.5; [ "$(stat -c %s $m/busy)" -gt "$a" ]'; kill $wr; exec 7>&-; $D unmount cust >/dev/null 2>&1; $D delete-snapshot $SD/RobustBoot-backup/live >/dev/null 2>&1
t "backup cache" $D backup $SD/RobustBoot-backup/ca cache; t "restore cache" $D restore $SD/RobustBoot-backup/ca cache; c "  /cache is open again" 'grep -q " /cache " /proc/mounts'; c "  the lock is gone" '[ ! -L /tmp/rb-op.lock ]'; $D delete-snapshot $SD/RobustBoot-backup/ca >/dev/null 2>&1
RB_PACK_SPLIT=100000 t "backup in several files" $D backup $SD/RobustBoot-backup/split boot cust; c "  more than one" 'ls $SD/RobustBoot-backup/split/boot.img.gz.1'; c "  checksums" 'cd $SD/RobustBoot-backup/split && sha256sum -c SHA256SUMS'
b0=$(sha256sum < $BY/boot); dd if=/dev/zero of=$BY/boot bs=1M count=2 conv=notrunc 2>/dev/null; t "restore from several files" $D restore $SD/RobustBoot-backup/split boot; c "  boot is back" '[ "$(sha256sum < $BY/boot)" = "$b0" ]'; t "delete it" $D delete-snapshot $SD/RobustBoot-backup/split
t "delete snapshot" $D delete-snapshot $SD/RobustBoot-backup/test
mkdir -p $SD/x/y; echo 1 > $SD/x/y/f; t "copy folder" true; mkdir -p $SD/to; t "copy folder into another" $D copy-file $SD/x $SD/to; c "  copied" '[ -f $SD/to/x/y/f ]'; t "rename" $D rename-file $SD/to/x new; c "  renamed" '[ -f $SD/to/new/y/f ]'; mkdir -p $SD/to2; t "move" $D move-file $SD/to/new $SD/to2; c "  moved" '[ -f $SD/to2/new/y/f ] && [ ! -e $SD/to/new ]'; t "delete" $D delete-file $SD/to2; c "  gone" '[ ! -e $SD/to2 ]'
c "a zip with a file over 2 GiB: its size" '[ "$(/system/bin/unzip -l /tmp/z64.zip | awk "\$4 == \"system.img\" {print \$1}")" = 2202009600 ]'; c "  a file of it" '[ "$(/system/bin/unzip -p /tmp/z64.zip last.txt)" = "the end" ]'; c "  unpacked as installers do" '/system/bin/unzip -oq /tmp/z64.zip "META-INF/*" -d /tmp/z64 && [ -s /tmp/z64/META-INF/com/android/metadata ]'; rm -rf /tmp/z64 /tmp/z64.zip
# archives and checksums (Files)
A=$SD/ar; mkdir -p "$A/my files/sub"; echo hello > "$A/my files/a.txt"; head -c 3000000 /dev/urandom > "$A/my files/sub/b.bin"; echo x > "$A/my files/sub/it's [1]*.txt"
t "zip a folder" $D zip "$A/my files"; c "  it is there" '[ -s "$A/my files.zip" ]'
t "extract it" $D extract "$A/my files.zip"; c "  beside the original, all of it" 'diff -r "$A/my files" "$A/my files (2)/my files"'
t "extract it again" $D extract "$A/my files.zip"; c "  a third name" '[ -d "$A/my files (3)" ]'
t "zip a file" $D zip "$A/my files/a.txt"; t "checksum" $D checksum "$A/my files/a.txt"; c "  the right one" 'grep -q "^done $(sha256sum < "$A/my files/a.txt" | cut -d" " -f1)" /tmp/rb-op.status'
( mkdir -p /tmp/ev/d && cd /tmp/ev/d && echo evil > ../evil.txt && bsdtar -P -cf "$A/evil.tar" ../evil.txt; ln -s /cache l; bsdtar -cf "$A/link.tar" l; rm l; mkdir l; echo in > l/through.txt; bsdtar -rf "$A/link.tar" l/through.txt )
$D extract "$A/evil.tar" >/dev/null 2>&1; c "nothing outside the folder (..)" '[ ! -e "$A/evil.txt" ] && [ ! -e "$SD/evil.txt" ]'
$D extract "$A/link.tar" >/dev/null 2>&1; c "nothing outside the folder (a link)" '[ ! -e /cache/through.txt ]'
head -c 1500000 "$A/my files.zip" > "$A/cut.zip"; $D extract "$A/cut.zip" >/dev/null 2>&1; echo junk > "$A/no.zip"; WANT=no t "not an archive" $D extract "$A/no.zip"
WANT=no t "extract outside a storage refused" $D extract /rb/os-types.conf; WANT=no t "zip outside a storage refused" $D zip /rb; c "no half-made leftovers" '[ -z "$(ls -A "$A" | grep "^.rb-new")" ]'; rm -rf "$A" /tmp/ev
echo keep > /cache/robustboot/keepme; echo x > /cache/junk; for f in ext4 f2fs; do umount /cache 2>/dev/null; $D format cache $f >/dev/null 2>&1; mount $BY/cache /cache 2>/dev/null || mount -t $f $BY/cache /cache; mkdir -p /cache/robustboot; echo keep > /cache/robustboot/keepme; echo x > /cache/junk; t "wipe cache ($f)" $D wipe cache; c "  still $f" 'grep -q " /cache $f " /proc/mounts'; done; echo x > /cache/junk2;  c "  RobustBoot's own files stay, the rest goes" '[ -f /cache/robustboot/keepme ] && [ ! -e /cache/junk ]'; t "wipe list: cache" $D wipe-list cache; t "repair cache" $D repair cache; mount $BY/cache /cache 2>/dev/null; t "save logs" $D save-logs $SD/logs rb kernel; c "  logs there" '[ -n "$(ls $SD/logs)" ]'; dd if=/dev/zero of=/tmp/sp bs=1M count=8 2>/dev/null; t "can-write boot" $D can-write boot; WANT=no t "can-write tz refused" $D can-write tz; WANT=no t "delete partition boot refused" $D part-delete boot; WANT=no t "restore from a folder without a backup" $D restore $SD/logs
mkdir -p /tmp/z/META-INF/com/google/android; printf '#!/system/bin/sh\necho "ui_print hello from the zip" >&$2\necho "ui_print" >&$2\n[ "$(getprop ro.product.device)" != "" ] && echo "ui_print device $(getprop ro.product.device)" >&$2\nexit 0\n' > /tmp/z/META-INF/com/google/android/update-binary; ZIPIT
[ -f /tmp/t.zip ] && t "install a zip" $D install /tmp/t.zip; grep -h "hello\|device " /tmp/rb-op.status
printf '#!/system/bin/sh\nexit 1\n' > /tmp/z/META-INF/com/google/android/update-binary; ZIPIT2
[ -f /tmp/t2.zip ] && WANT=no t "a failing zip is reported" $D install /tmp/t2.zip
c "  its log is kept for a report, the reason in it" 'f=$(ls /cache/robustboot/job-logs/*-install-fail.txt.gz | tail -1); gunzip -c $f | grep -q "^fail the installer stopped" && gunzip -c $f | grep -q "== log, RobustBoot"'
c "  and not more than 20 of them" 'for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22; do sh /system/bin/rb-do.sh flash /tmp/none recovery; done; [ $(ls /cache/robustboot/job-logs | wc -l) = 20 ]' 
# a Linux in one partition (kind linux): its zip names "distro", it goes into a partition of another name
export RB_TEST=1
lin() { mkdir -p /tmp/lr; mount $BY/root9 /tmp/lr || return 1; "$@"; _x=$?; umount /tmp/lr; return $_x; }
IT=/cache/robustboot/items; mkdir -p $IT
printf 'zip=/tmp/lx.zip\nitem=small-linux\nname=Small Linux\ndisk=%s\nnew=root9 104857600 ext4 other\nmap=distro root9\nmap=system root9\n' $RBDISK > /tmp/planl
t "install a Linux zip as a new system" $D install-zip /tmp/planl
grep -q "^fail" /tmp/rb-op.status && tail -40 /tmp/rb-op.log | cut -c1-200 | sed "s/^/    log: /"
c "  its boot image starts from its own partition" 'grep -aq "root=PARTLABEL=root9 rw" $IT/small-linux/boot.img && ! grep -aq "PARTLABEL=distro" $IT/small-linux/boot.img'
c "  its fstab too" 'lin grep -q "^PARTLABEL=root9 / ext4" /tmp/lr/etc/fstab'
c "  the item says which Linux it is" 'grep -q "^os=Small Linux" $IT/small-linux/item'
c "  the file system fills the partition" '[ $(lin df -m /tmp/lr | awk "END {print \$(NF-4) + 0}") -gt 80 ]'
c "  the boot item" 'grep -qx "kind=linux" $IT/small-linux/item && grep -qx "uses=root9:sys" $IT/small-linux/item'
lin touch /tmp/lr/mine; sed -i '/^new=\|^disk=/d; s/^name=.*/name=Again/' /tmp/planl
WANT=no t "the same item without being asked to replace it: refused" $D install-zip /tmp/planl
RB_REPLACE=1 t "install it over the old one" $D install-zip /tmp/planl; c "  the old files are gone, the new name is there" 'lin [ ! -e /tmp/lr/mine ] && grep -qx "name=Again" $IT/small-linux/item'
# /sdcard: the internal storage, mounted there as long as /data is
UD=$(readlink -f $BY/userdata); umount /data 2>/dev/null; mount -t tmpfs -o ro tmpfs /sdcard; mkdir -p /data
c "/sdcard: closed, nothing can be written there" '! touch /sdcard/x'
mkfs.ext4 -qF $UD 2>/dev/null || mke2fs -qF -t ext4 $UD; mount -t ext4 $UD /data
t "  an operation with /data open, no Android has made its folder yet" $D can-write cust; c "  /sdcard is /data's top" 'touch /sdcard/top && [ -e /data/top ]'
mkdir -p /data/media/0; t "  now with Android's folder" $D can-write cust
c "  /sdcard is the internal storage, mounted once" 'echo hi > /sdcard/a.txt && [ "$(cat /data/media/0/a.txt)" = hi ] && [ ! -e /sdcard/top ] && [ $(grep -c " /sdcard " /proc/mounts) = 2 ]'
t "  checksum of /sdcard/a.txt" $D checksum /sdcard/a.txt
WANT=no t "  backup of userdata onto itself by /sdcard: refused" $D backup /sdcard/bk userdata
t "  backup of cust to /sdcard" $D backup /sdcard/bk cust; c "  it is there" '[ -s /data/media/0/bk/SHA256SUMS ]'; WANT=no t "  restore of userdata from itself: refused" $D restore /sdcard/bk userdata
rm -rf /data/media/0/bk; t "  backup of userdata, with both mounts" $D backup $SD/bkud userdata; rm -rf $SD/bkud; c "  still writable" 'timeout 5 touch /sdcard/b'
cp /tmp/lx.zip /sdcard/lx.zip; sed 's#^zip=.*#zip=/sdcard/lx.zip#' /tmp/planl > /tmp/pland; RB_REPLACE=1 t "  install a system from /sdcard" $D install-zip /tmp/pland
mkdir /data/app; touch /data/app/x; t "  a file elsewhere in /data can be deleted too" $D delete-file /data/app/x; c "  gone" '[ ! -e /data/app/x ]'; WANT=no t "  one outside of any storage: refused" $D delete-file /rb/device.env
c "  the model lists all of /data" 'sh /system/bin/rb-model.sh 2>/dev/null | grep -qx "storage=Data|/data|data"'
[ -f /tmp/t.zip ] && cp /tmp/t.zip /sdcard/t.zip && t "  install a zip from /sdcard" $D install /sdcard/t.zip
mkdir -p /data/app/one /data/system; echo mine > /sdcard/photo; t "  factory reset" $D wipe data
c "  apps gone, the user's files there, by both names" '[ ! -e /data/app ] && [ "$(cat /sdcard/photo)" = mine ] && [ "$(cat /data/media/0/photo)" = mine ]'
O=/cache/robustboot/items/ott; mkdir -p $O /mnt/rbos/ottd /data/app/two; printf 'name=Other\nkind=android\nuses=otts:sys,ottd:data\n' > $O/item   # an Android with partitions of its own
WANT=no t "  factory reset of another Android, its data not open" $D wipe data ottd; mount -t tmpfs o /mnt/rbos/ottd; mkdir -p /mnt/rbos/ottd/app/x /mnt/rbos/ottd/media/0 /mnt/rbos/ottd/system; echo hers > /mnt/rbos/ottd/media/0/photo
t "  factory reset of another Android" $D wipe data ottd; c "  its apps gone, its files there; /data untouched" '[ ! -e /mnt/rbos/ottd/app ] && [ "$(cat /mnt/rbos/ottd/media/0/photo)" = hers ] && [ -e /data/app/two ]'
WANT=no t "  one of a partition no Android uses: refused" $D wipe data persist; umount /mnt/rbos/ottd; rm -rf $O /cache/robustboot/items/ott /data/app
$D unmount cust >/dev/null 2>&1; $D format cust ext4 >/dev/null 2>&1; mkdir -p $O /tmp/od; mount -t ext4 $BY/cust /tmp/od; mkdir -p /tmp/od/app/x /tmp/od/media/0 /tmp/od/system; echo hers > /tmp/od/media/0/photo; umount /tmp/od; printf 'name=Older\nkind=android\nuses=otts:sys,cust:data\n' > $O/item   # no metadata partition, not encrypted (Android 9 and older)
t "factory reset of an older Android whose data is not open: opened for it" $D wipe data cust; c "  its apps gone, its files there; Storage lists it" '[ ! -e /mnt/rbos/cust/app ] && [ "$(cat /mnt/rbos/cust/media/0/photo)" = hers ] && grep -q "^cust|otts||Older" /tmp/rb-osdata'
umount /mnt/rbos/cust; rm -rf $O /tmp/rb-osdata
t "  advanced wipe: internal storage" $D wipe-list internal; c "  all gone; /sdcard is the new, empty /data, writable" '[ ! -e /sdcard/photo ] && touch /sdcard/new && [ -e /data/new ] && [ $(grep -c " /sdcard " /proc/mounts) = 2 ]'
t "  format userdata" $D format userdata ext4; c "  /sdcard follows" '[ ! -e /sdcard/new ]'; mount | grep -q " /data " || mount $UD /data; mkdir -p /data/media/0; t "  (an operation)" $D can-write cust
t "  unmount userdata" $D unmount userdata; c "  both are gone" '! grep -q " /data " /proc/mounts && ! touch /sdcard/x && [ $(grep -c " /sdcard " /proc/mounts) = 1 ]'
mkdir -p /data; grep -q " /data " /proc/mounts || { mount -t tmpfs none /data; dm=1; }; mkdir -p /data/media/0; cp /tmp/lx.zip "/data/media/0/my linux.zip"
sed 's#^zip=.*#zip=/data/media/0/my linux.zip#' /tmp/planl > /tmp/pland; RB_REPLACE=1 t "install it from the internal storage (/data is hidden from the installer)" $D install-zip /tmp/pland
c "  the zip is still there" 'cmp -s /tmp/lx.zip "/data/media/0/my linux.zip"'; rm -f "/data/media/0/my linux.zip"; [ -n "$dm" ] && umount /data
sed -i '/^map=distro/d' /tmp/planl; RB_REPLACE=1 WANT=no t "a plan without its partition: refused" $D install-zip /tmp/planl
rm -rf $IT/small-linux; $D part-delete root9 >/dev/null 2>&1; c "  its partition is gone again" '[ ! -e $BY/root9 ]'
export RB_TEST=1; G() { sgdisk -p /dev/block/$RBDISK | awk '$1 ~ /^[0-9]+$/ {print $1, $7}' | tail -3 | tr '\n' ' '; }
size() { echo $(( $(cat /sys/class/block/$(basename $(readlink -f $BY/$1))/size) / 2048 )); }
before=$(sgdisk -p /dev/block/$RBDISK | awk '$1 ~ /^[0-9]+$/ && $1 < 48' | sha256sum)
t "wipe everything, /metadata without a file system" $D wipe everything
umount /data 2>/dev/null; o=$(readlink -f $BY/oem); blockdev --setrw $o; mke2fs -q -t ext4 $o >/dev/null 2>&1; mkdir -p /tmp/om; mount $o /tmp/om; mkdir -p /tmp/om/vold/metadata_encryption/key; echo x > /tmp/om/other; umount /tmp/om
t "wipe everything, with a key in /metadata" $D wipe everything; c "  /data is userdata, not cache" '[ "$(awk "\$2==\"/data\"{print \$1}" /proc/mounts | tail -1 | xargs readlink -f)" = "$(readlink -f $BY/userdata)" ]'; umount /data 2>/dev/null; mount -o ro $o /tmp/om; c "  the key is gone, the rest stays" '[ ! -e /tmp/om/vold/metadata_encryption ] && [ -f /tmp/om/other ]'; umount /tmp/om
blockdev --setrw $o; dd if=/dev/zero of=$o bs=1024 seek=2 count=200 conv=notrunc 2>/dev/null; mkdir -p /tmp/ud; $D format userdata ext4 >/dev/null 2>&1; mount $BY/userdata /tmp/ud; echo mine > /tmp/ud/f; for i in $(seq 1 200); do head -c $((i * 3000)) /dev/urandom > /tmp/ud/r$i; done; (cd /tmp/ud && sha256sum r* > /tmp/ud.sum); umount /tmp/ud
WANT=no t "wipe everything, /metadata broken: stops" $D wipe everything; mount $BY/userdata /tmp/ud 2>/dev/null; c "  and nothing was erased" '[ "$(cat /tmp/ud/f)" = mine ]'; dd if=/dev/zero of=$o bs=1M count=1 conv=notrunc 2>/dev/null
c "userdata is mounted by its by-name path now" 'grep -q "by-name/userdata /tmp/ud" /proc/mounts'
t "resize userdata 600 -> 300 MiB, files kept, while mounted" $D resize-part userdata 314572800 keep; sleep 1; c "  300 MiB" '[ $(size userdata) = 300 ]'; mount $BY/userdata /tmp/ud; c "  the file and 200 others unchanged" '[ "$(cat /tmp/ud/f)" = mine ] && cd /tmp/ud && sha256sum -c /tmp/ud.sum && cd /'; cd /; umount /tmp/ud
printf 'disk=%s\nnew=aa9 20971520 none other after=userdata\nnew=bb9 20971520 none\nnew=cc9 20971520 none other after=userdata\n' $RBDISK > /tmp/plan; t "three in the same free space, two after a named one, one anywhere" $D partition /tmp/plan; c "  side by side, no overlap" '[ -e $BY/aa9 ] && [ -e $BY/bb9 ] && [ -e $BY/cc9 ]'; for x in cc9 bb9 aa9; do $D part-delete $x >/dev/null 2>&1; done
printf 'disk=%s\nnew=super9 104857600 ext4\nnew=data9 rest f2fs\n' $RBDISK > /tmp/plan; t "two new partitions after it" $D partition /tmp/plan; c "  both there: $(G)" '[ -b $(readlink -f $BY/super9) ] && [ -b $(readlink -f $BY/data9) ]'
umount $BY/data9 2>/dev/null; mkdir -p /tmp/super8.was; mount $BY/data9 /tmp/super8.was; cp /tmp/t.zip /tmp/super8.was/rom.zip; printf 'disk=%s\nzip=/tmp/super8.was/rom.zip\nshrink=data9 104857600 ext4\n' $RBDISK > /tmp/plan2; WANT=no t "a plan that would erase the ROM file's own partition: refused" $D partition /tmp/plan2; c "  the file is there" '[ -s /tmp/super8.was/rom.zip ]'; umount /tmp/super8.was
mkdir -p /tmp/s9; mount $BY/super9 /tmp/s9; c "  mounted" 'grep -q /tmp/s9 /proc/mounts'
sed -i '/^data9$/d' /cache/robustboot/made; WANT=no t "delete super9, one RobustBoot did not make after it: refused" $D part-delete super9; echo data9 >> /cache/robustboot/made   # not mounted meanwhile: off the list, the write guard closes it
umount /tmp/s9; mount $BY/data9 /tmp/s9; for i in $(seq 1 60); do head -c $((i * 7000)) /dev/urandom > /tmp/s9/r$i; done; (cd /tmp/s9 && sha256sum r* > /tmp/s9.sum)
S9() { mount $BY/data9 /tmp/s9 && (cd /tmp/s9 && sha256sum -c /tmp/s9.sum >/dev/null) && umount /tmp/s9; }
nohole() { sgdisk -p /dev/block/$RBDISK | awk '$1 ~ /^[0-9]+$/ {n++; if ($1 != n) bad = 1} END {exit bad}'; }
d9=$(size data9); e9=$(cat /sys/class/block/$(basename $(readlink -f $BY/data9))/start)
t "delete super9, in the middle of the table, data9 mounted" $D part-delete super9; c "  no hole, data9 at its old place with its files: $(G)" 'nohole && [ ! -e $BY/super9 ] && [ $(size data9) = $d9 ] && [ $(cat /sys/class/block/$(basename $(readlink -f $BY/data9))/start) = $e9 ] && S9'
if [ $d9 -gt 100 ]; then WANT=no t "f2fs, more in it than fits before it, files kept: refused" $D resize-part data9 $(( (d9 + 90) * 1048576 )) keep; c "  as it was" '[ ! -e $BY/rb_move ] && S9'; fi
t "make data9 80 MiB, ext4" $D resize-part data9 83886080 ext4; mount $BY/data9 /tmp/s9; for i in $(seq 1 60); do head -c $((i * 7000)) /dev/urandom > /tmp/s9/r$i; done; (cd /tmp/s9 && sha256sum r* > /tmp/s9.sum)
t "grow it over the room after and before it, files kept, mounted" $D resize-part data9 $(( (d9 + 90) * 1048576 )) keep; c "  it moved, $(size data9) MiB, all files unchanged: $(G)" 'nohole && [ $(size data9) = $((d9 + 90)) ] && [ $(cat /sys/class/block/$(basename $(readlink -f $BY/data9))/start) -lt $e9 ] && S9 && [ ! -e $BY/rb_move ] && ! grep -q rb_move /cache/robustboot/made'
$D part-delete data9 >/dev/null 2>&1; printf 'disk=%s\nnew=gap9 62914560 none\nnew=data9 125829120 ext4\n' $RBDISK > /tmp/plan; $D partition /tmp/plan >/dev/null 2>&1; mount $BY/data9 /tmp/s9; for i in $(seq 1 40); do head -c $((i * 7000)) /dev/urandom > /tmp/s9/r$i; done; (cd /tmp/s9 && sha256sum r* > /tmp/s9.sum); umount /tmp/s9; $D part-delete gap9 >/dev/null 2>&1
t "120 MiB of ext4 into 60 MiB before it and the room after" $D resize-part data9 $(( 230 * 1048576 )) keep; c "  $(size data9) MiB, all files unchanged" 'nohole && [ $(size data9) = 230 ] && S9'
mount $BY/data9 /tmp/s9; t "delete data9 while mounted" $D part-delete data9; c "  unmounted and gone: $(G)" '! grep -q /tmp/s9 /proc/mounts && [ ! -e $BY/data9 ]'
sleep 1; t "resize userdata back to 600 MiB, files kept" $D resize-part userdata 629145600 keep; sleep 1; mount $BY/userdata /tmp/ud; c "  $(size userdata) MiB, all files unchanged" '[ "$(cat /tmp/ud/f)" = mine ] && [ $(size userdata) = 600 ] && cd /tmp/ud && sha256sum -c /tmp/ud.sum && cd /'; cd /; umount /tmp/ud
# a table write that goes wrong: tried on a copy, written, put back. sgdisk is replaced by one that damages what it writes
c "a copy of each table is on the SD card" 'ls $SD/RobustBoot-tables/*.gpt'
printf 'disk=%s\nshrink=userdata 524288000 ext4\nnew=bad9 rest ext4\n' $RBDISK > /tmp/planb; cp /rb/bin/sgdisk /tmp/sgdisk.real
E() { dd if=/dev/block/$RBDISK bs=512 count=34 2>/dev/null | sha256sum; }; e0=$(E)
badsg() { printf '#!/system/bin/sh\nfor l; do :; done\n/tmp/sgdisk.real "$@" || exit 1\ncase " $* " in *" -n "*) ;; *) exit 0 ;; esac\ncase $l in %s) %s ;; esac\nexit 0\n' "$1" "$2" > /tmp/sgdisk.bad; chmod 755 /tmp/sgdisk.bad; mount --bind /tmp/sgdisk.bad /rb/bin/sgdisk; }
why() { tail -1 /tmp/rb-op.status; }
badsg '/tmp/*' '/tmp/sgdisk.real -d 20 $l >/dev/null'; WANT=no t "a change that would leave a hole: stopped on the copy" $D partition /tmp/planb; umount /rb/bin/sgdisk
c "  the disk was not touched: $(why)" '[ "$(E)" = "$e0" ] && why | grep -q "nothing was written"'
badsg '/dev/*' '/tmp/sgdisk.real -d 20 $l >/dev/null'; WANT=no t "a hole on the disk itself" $D partition /tmp/planb; umount /rb/bin/sgdisk
c "  the old table is back: $(why)" '[ "$(E)" = "$e0" ] && nohole && why | grep -q "the old one is back"'
badsg '/dev/*' '/tmp/sgdisk.real -c 5:other $l >/dev/null'; WANT=no t "another entry changed on the disk" $D partition /tmp/planb; umount /rb/bin/sgdisk; c "  the old table is back" '[ "$(E)" = "$e0" ]'
badsg '/dev/*' 'dd if=/dev/zero of=$l bs=512 count=34 conv=notrunc 2>/dev/null'; WANT=no t "the main table gone" $D partition /tmp/planb; umount /rb/bin/sgdisk; c "  the old table is back" '[ "$(E)" = "$e0" ]'
blockdev --setrw $o; mke2fs -q -F -t ext4 $o >/dev/null 2>&1   # it was damaged above
printf 'disk=%s\nshrink=userdata 524288000 ext4\nnew=aa9 20971520 none\nnew=bb9 20971520 none\nnew=cc9 20971520 none\n' $RBDISK > /tmp/planc; $D partition /tmp/planc >/dev/null 2>&1; a9=$(cat /sys/class/block/$(basename $(readlink -f $BY/aa9))/partition); e1=$(E)
badsg '/tmp/*' "/tmp/sgdisk.real -d $a9 \$l >/dev/null"; WANT=no t "a hole among the entries that may change" $D part-delete aa9; umount /rb/bin/sgdisk; c "  found as a hole: $(why)" '[ "$(E)" = "$e1" ] && why | grep -q "would be empty, in the middle"'
for x in cc9 bb9 aa9; do $D part-delete $x >/dev/null 2>&1; done; t "  userdata as it was" $D resize-part userdata 629145600 ext4
# a Linux that lives in userdata itself
umount /data /tmp/ud 2>/dev/null; mkdir -p $IT/lin-ud /data; printf 'name=Lin UD\nkind=linux\nuses=userdata:sys\n' > $IT/lin-ud/item; echo its own kernel > $IT/lin-ud/boot.img; true
$D format userdata ext4 >/dev/null 2>&1; umount /data 2>/dev/null; mount $BY/userdata /data; mkdir -p /data/etc; echo ub > /data/etc/x
WANT=no t "a Linux in userdata: factory reset refused" $D wipe data; c "  its files are there" '[ "$(cat /data/etc/x)" = ub ]'
umount /data; [ ! -x /rb/unlock/rb-unlock-env.sh ] || { t "  not opened as Android's /data" $D unlock-data; c "  not mounted" '! grep -q " /data " /proc/mounts'; }
c "  the model says so" 'sh /system/bin/rb-model.sh 2>/dev/null | grep -qx "bootuses=lin-ud|userdata:sys"'
t "  wiping internal storage erases it, and says so" $D wipe everything; c "  said" 'grep -q "Lin UD was in it" /tmp/rb-op.status'
umount /data 2>/dev/null; t "  deleted in Systems: userdata is internal storage again" $D delete-item lin-ud free; c "  mounted, empty" 'grep -q " /data " /proc/mounts && [ ! -e /data/etc ]'; umount /data 2>/dev/null; $D format userdata ext4 >/dev/null 2>&1; umount /data 2>/dev/null
WANT=no t "resize system-critical sbl1 refused" $D resize-part sbl1 2097152 keep; WANT=no t "resize boot refused" $D resize-part boot 33554432 keep
after=$(sgdisk -p /dev/block/$RBDISK | awk '$1 ~ /^[0-9]+$/ && $1 < 48' | sha256sum); c "the other 47 table entries never changed" '[ "$before" = "$after" ]'
sh /system/bin/rb-model.sh > /tmp/model 2>/tmp/model.err; c "model made ($(wc -l < /tmp/model) lines)" '[ $(wc -l < /tmp/model) -gt 60 ]'; grep -E "^(device_name|codename|name)=" /tmp/model
rb-ui --model /tmp/model --snapshot /tmp/shots >/tmp/ui.log 2>&1; mkdir -p /tmp/shots; rb-ui --model /tmp/model --snapshot /tmp/shots >/tmp/ui.log 2>&1; c "every screen draws ($(ls /tmp/shots | wc -l))" '[ $(ls /tmp/shots | wc -l) -ge 55 ]'
# Android's key partition left mounted when the phone went off: its journal is replayed, not refused; then the data goes
umount /data 2>/dev/null; O=$(readlink -f $BY/oem); blockdev --setrw $O; mke2fs -q -t ext4 $O; mkdir -p /tmp/om; mount -t ext4 $O /tmp/om; mkdir -p /tmp/om/vold; echo k > /tmp/om/vold/key; sync
dd if=$O of=/tmp/unclean bs=1M 2>/dev/null; umount /tmp/om; dd if=/tmp/unclean of=$O bs=1M 2>/dev/null; rm -f /tmp/unclean
c "the key partition is one the phone went off with" 'tune2fs -l $O | grep -q needs_recovery'; blockdev --setro $O
c "  the kernel alone cannot open it" '! mount -t ext4 -o ro $O /tmp/om'; umount /tmp/om 2>/dev/null
t "  wipe internal storage with it" $D wipe everything; umount /data 2>/dev/null; sh /system/bin/rb-part-class.sh --apply >/dev/null
# an Android without a super partition: vendor on cust, /metadata on oem, its boot image behind a second bootloader
printf 'zip=/cache/al.zip\nitem=al\nname=Al\ndisk=%s\nnew=super8 25165824 none system\nnew=data8 104857600 f2fs-android data\nnew=cus8 16777216 none other\nnew=md8 16777216 ext4 meta\nmap=system super8\nmap=cust cus8\nmode=zip\n' $RBDISK > /tmp/plana
own=$(getprop ro.product.device)
cp /al.zip /cache/al.zip; WANT=no t "Android zip for another name: refused" $D install-zip /tmp/plana; c "  nothing made" '[ ! -e $BY/super8 ]'
WANT=no t "  the same in plain install" $D install /cache/al.zip
echo /cache/al.zip > /tmp/rb-side.zip; WANT=no t "  the same from the computer" $D install-zip /tmp/plana; c "  the computer hears that it failed" '[ -e /tmp/rb-side.use ] && [ "$(cat /tmp/rb-side.end)" != 0 ]'
rm -f /tmp/rb-side.*; echo /cache/other.zip > /tmp/rb-side.zip; $D checksum /cache/al.zip >/dev/null 2>&1; WANT=no t "  one from the phone meanwhile" $D install-zip /tmp/plana; c "  that is not told to the computer" '[ ! -e /tmp/rb-side.use ] && [ ! -e /tmp/rb-side.end ]'; rm -f /tmp/rb-side.*
# Wi-Fi firmware on a modem partition that keeps its names in capitals (ugg)
M=$(readlink -f $BY/modem); blockdev --setrw $M; dd if=/dev/zero of=$M bs=1M count=4 conv=notrunc 2>/dev/null; busybox mkfs.vfat $M >/dev/null 2>&1 || /rb/bin/busybox mkfs.vfat $M; mkdir -p /tmp/mm; mount -t vfat -o shortname=win95 $M /tmp/mm; mkdir /tmp/mm/image; for e in MDT B00; do echo x > /tmp/mm/image/WCNSS.$e; done; umount /tmp/mm; blockdev --setro $M
sh /system/bin/rb-wifi.sh on >/dev/null 2>&1; c "Wi-Fi firmware named in capitals is found" '[ -e /tmp/rb-fw/fw/wcnss.mdt ] && [ -e /tmp/rb-fw/fw/wcnss.b00 ]'; cat /tmp/rb-wifi.state; umount /tmp/rb-fw/modem /tmp/rb-fw/persist 2>/dev/null; rm -f /tmp/rb-wifi-used
modem_was=$(readlink $BY/modem); /rb/bin/busybox truncate -s 40M /tmp/empty.img; /rb/bin/mkfs.fat -F 32 /tmp/empty.img >/dev/null; el=$(losetup -f); losetup $el /tmp/empty.img; ln -sfn $el $BY/modem; rm -rf /tmp/rb-fw/fw
sh /system/bin/rb-wifi.sh on >/dev/null 2>&1; c "an empty modem partition is named as such" 'grep -q "modem partition is empty" /tmp/rb-wifi.state'; umount /tmp/rb-fw/modem /tmp/rb-fw/persist 2>/dev/null; losetup -d $el; ln -sfn "$modem_was" $BY/modem; rm -f /tmp/empty.img /tmp/rb-wifi-used
# the persist partition's labels, when another Android starts than last time (rb-labels.sh)
P=$(readlink -f $BY/persist); lab() { sh /system/bin/rb-labels.sh /cache/robustboot/items/$1/boot.img; }; sums() { (cd /tmp/pp && find . -exec stat -c '%n %a %u %g %s %Y' {} + | sort; find . -type f -exec sha256sum {} + | sort; find . -exec getfattr -n security.selinux {} \; 2>/dev/null) | sha256sum; }
marks() { mount -t ext4 -o ro,noload $P /tmp/pp; for a in restorecon_last sehash; do find /tmp/pp -exec getfattr -n security.$a {} \; 2>/dev/null; done | grep -ac '^security'; umount /tmp/pp; }
state() { mount -t ext4 -o ro,noload $P /tmp/pp; sums; umount /tmp/pp; }
mark() { blockdev --setrw $P; mount -t ext4 $P /tmp/pp; for x in /tmp/pp /tmp/pp/rfs /tmp/pp/rfs/msm; do setfattr -n security.restorecon_last -v old $x; setfattr -n security.sehash -v new $x; done; umount /tmp/pp; blockdev --setro $P; }
rm -f /cache/robustboot/labels-of; mkdir -p /tmp/pp; for n in la:android lb:android lc:linux; do mkdir -p /cache/robustboot/items/${n%:*}; printf "name=${n%:*}\nkind=${n#*:}\nsha256=1\n" > /cache/robustboot/items/${n%:*}/item; done
blockdev --setrw $P; busybox mke2fs -t ext4 $P >/dev/null 2>&1 || mke2fs -q -t ext4 -F $P >/dev/null 2>&1; mount -t ext4 $P /tmp/pp; mkdir -p /tmp/pp/rfs/msm; echo calibration > /tmp/pp/WCNSS_qcom_wlan_nv.bin; echo x > /tmp/pp/rfs/msm/f; setfattr -n security.selinux -v u:object_r:persist_file:s0 /tmp/pp/WCNSS_qcom_wlan_nv.bin; umount /tmp/pp; mark; was=$(state)
c "labels: a Linux system starts: persist as it was" '[ -z "$(lab lc)" ] && [ "$(marks)" = 6 ] && [ ! -e /cache/robustboot/labels-of ]'
c "labels: an Android starts: the notes are gone" 'lab la | grep -q "sets the shared labels again" && [ "$(marks)" = 0 ]'; mark
c "labels: the same Android again: nothing written" '[ -z "$(lab la)" ] && [ "$(marks)" = 6 ]'
c "labels: another Android: gone again" 'lab lb | grep -q again && [ "$(marks)" = 0 ]'; mark
sed -i s/sha256=1/sha256=2/ /cache/robustboot/items/lb/item; c "labels: another Android in the same menu entry: gone again" 'lab lb | grep -q again && [ "$(marks)" = 0 ]'
c "labels: files, rights, times and labels as before" '[ -n "$was" ] && [ "$(state)" = "$was" ]'
c "labels: persist cannot be written afterwards, nothing mounted" '[ "$(blockdev --getro $P)" = 1 ] && ! grep -q rb-labels /proc/mounts'; mark
mount -t ext4 -o ro,noload $P /tmp/pp; c "labels: persist in use: a note, not written" 'lab la | grep -q "note: persist is in use"'; umount /tmp/pp; c "labels:   and tried again next time" '[ "$(marks)" = 6 ] && lab la | grep -q again'
blockdev --setrw $P; dd if=/dev/zero of=$P bs=1M count=2 conv=notrunc 2>/dev/null; blockdev --setro $P; c "labels: persist without a file system: a note, the start goes on" 'lab lb | grep -q "note: persist does not open" && lab lb; [ "$(blockdev --getro $P)" = 1 ]'
rm -rf /cache/robustboot/items/la /cache/robustboot/items/lb /cache/robustboot/items/lc /cache/robustboot/labels-of /tmp/pp
grep -v "^new=md8" /tmp/plana > /tmp/planb; RB_AS_DEVICE=1 WANT=no t "  no metadata partition planned: refused" $D install-zip /tmp/planb; c "  nothing made" '[ ! -e $BY/super8 ]'
echo /cache/al.zip > /tmp/rb-side.zip; RB_AS_DEVICE=1 t "  installed because the user says so" $D install-zip /tmp/plana; c "  the computer hears that it worked" '[ "$(cat /tmp/rb-side.end)" = 0 ]'; rm -f /tmp/rb-side.*; c "  the phone has its own name again" '[ -n "$own" ] && [ "$(getprop ro.product.device)" = "$own" ]'
# an addition for it later on: its installer finds that system's partitions and boot image under the usual names, the others locked
mkdir -p /tmp/ad/META-INF/com/google/android; cat > /tmp/ad/META-INF/com/google/android/update-binary <<'A'
#!/system/bin/sh
echo "ui_print Adding" > /proc/self/fd/$2; B=/dev/block/bootdevice/by-name; [ -e $B ] || B=/dev/block/by-name; ls -l $B/ > /tmp/ad.seen
[ -e /tmp/ad.stop ] && exit 7
d=/dev/block/mapper/system; [ -e $d ] || d=$B/system
mkdir -p /tmp/adm; mount -t ext4 $d /tmp/adm && echo added > /tmp/adm/added && umount /tmp/adm || exit 1
[ -e /tmp/ad.boot ] && printf 'X' | dd of=$B/boot bs=1 seek=100 conv=notrunc
dd if=/dev/zero of=/dev/block/by-name/recovery bs=512 count=1 conv=notrunc && exit 1
exit 0
A
( cd /tmp/ad && bsdtar --format zip -cf /cache/add.zip META-INF ); I=/cache/robustboot/items/al; mke2fs -q -F -t ext4 $BY/super8; cp $I/boot.img /tmp/al-boot; cp /tmp/a.img /tmp/rec-was; head -c 1048576 $BY/recovery > /tmp/rec-was
t "a zip added to it later" $D install-add /cache/add.zip al; grep -vE "^(title|progress)" /tmp/rb-op.status | sed "s/^/      /" | tail -14
c "  on its system partition, its boot image as before, recovery untouched" 'mkdir -p /tmp/am; mount -o ro $BY/super8 /tmp/am && grep -q added /tmp/am/added; r=$?; umount /tmp/am; [ $r = 0 ] && cmp /tmp/al-boot $I/boot.img && head -c 1048576 $BY/recovery | cmp -s - /tmp/rec-was'
c "  the links are the phone's again" '[ "$(readlink -f $BY/system)" != "$(readlink -f $BY/super8)" ]'
mount $BY/super8 /tmp/am; rm -f /tmp/am/added; mkdir -p "/tmp/am/app/A b"; echo x > "/tmp/am/app/A b/x.apk"; echo y > /tmp/am/keep; setfattr -n security.selinux -v u:object_r:system_file:s0 /tmp/am; setfattr -n security.selinux -v u:object_r:vendor_file:s0 /tmp/am/keep; umount /tmp/am
t "  one whose files get no security label" $D install-add /cache/add.zip al; mount -o ro $BY/super8 /tmp/am; c "  they have their folder's, one set already stays" '[ "$(cd /tmp/am && for f in added app "app/A b" "app/A b/x.apk"; do getfattr -n security.selinux "$f"; done 2>/dev/null | grep -c "u:object_r:system_file:s0")" = 4 ] && getfattr -n security.selinux /tmp/am/keep | grep -q vendor_file && grep -q "4 new files got" /tmp/rb-op.status'; umount /tmp/am
touch /tmp/ad.boot; t "  one that changes the boot image" $D install-add /cache/add.zip al; c "  the new one is kept, with its checksum" '! cmp -s /tmp/al-boot $I/boot.img && [ "$(sha256sum $I/boot.img | cut -d" " -f1)" = "$(sed -n "s/^sha256=//p" $I/item)" ]'; rm /tmp/ad.boot
touch /tmp/ad.stop; WANT=no t "  one that stops: said" $D install-add /cache/add.zip al; rm /tmp/ad.stop; WANT=no t "  a system that is not there" $D install-add /cache/add.zip nobody
dd if=$BY/super8 of=/tmp/super8.was bs=1M 2>/dev/null; mkdir -p /dev/block/mapper; ( rb-lp init $BY/super8 super8; rb-lp create $BY/super8 system 12582912; rb-lp map $BY/super8 "" rw; ls -l /dev/block/mapper /dev/block/dm-* /dev/dm-*; mke2fs -q -F -t ext4 /dev/block/mapper/system; rb-lp dm-remove system ) 2>&1 | sed "s/^/      lp: /"
t "  the same system with dynamic partitions" $D install-add /cache/add.zip al; c "  on its own system, and nothing stays mapped" '! rb-lp dm-list | grep -q "^system" && rb-lp map $BY/super8 "" rw && mount -o ro /dev/block/mapper/system /tmp/am && grep -q added /tmp/am/added; r=$?; umount /tmp/am; rb-lp dm-remove system; [ $r = 0 ]'; dd if=/tmp/super8.was of=$BY/super8 bs=1M 2>/dev/null; rm -rf /tmp/super8.was
echo /cache/add.zip > /tmp/rb-side.zip; t "  from the computer" $D install-add /cache/add.zip al; c "  the computer hears that it worked" '[ "$(cat /tmp/rb-side.end)" = 0 ]'; rm -rf /tmp/rb-side.* /tmp/ad /tmp/ad.seen
. /system/bin/rb-img.sh; BB=/rb/bin/busybox; AL=$IT/al/boot.img
c "  the second bootloader is still in front" '[ "$(img_start $AL)" = 524288 ] && dd if=$AL bs=1 skip=2048 count=6 2>/dev/null | grep -q SECOND'
c "  plain: device trees after the kernel" 'img_plain $AL /tmp/alp && [ "$(img_u32 /tmp/alp 40)" = 0 ] && dd if=/tmp/alp bs=1 skip=2048 count=6004 2>/dev/null | tail -c 4 | grep -q TREE'
mkdir -p /tmp/am; mount -t ext4 -o ro $BY/cus8 /tmp/am; c "  vendor's fstab: its own names, the same length" 'grep -q "^/dev/block/by-name/data8    /data" /tmp/am/etc/fstab.al && grep -q "^/dev/block/by-name/md8 /metadata" /tmp/am/etc/fstab.al && grep -q "^/dev/block/by-name/cus8 /vendor" /tmp/am/etc/fstab.al && grep -q "by-name/persist /mnt" /tmp/am/etc/fstab.al'; umount /tmp/am
c "  its data formatted as its fstab says" '[ "$(blkid -o value -s TYPE $BY/data8)" = ext4 ]'; c "  its parts in the item" 'grep -q "^uses=super8:sys,data8:data,md8:meta,persist:fw,cus8:sys" $IT/al/item'
# Android 7's image tool leaves the end of the inode bitmap unset: harmless, any other fault is not
( . /system/bin/rb-img.sh; LOG=/tmp/x4.log; B=/tmp/x4; BB=/rb/bin/busybox; say() { :; }; eval "$(sed -n '/^ext4_check() {/,/^}/p' /system/bin/rb-do.d/install-item.sh)"; mkdir -p $B
  printf '#!/system/bin/sh\necho "Pass 5"; echo "Padding at end of inode bitmap is not set. Fix? no"; cat /tmp/x4.more 2>/dev/null; exit 4\n' > $B/e2fsck; chmod 755 $B/e2fsck; rm -f /tmp/x4.more
  ext4_check /dev/null && : > /tmp/x4.a; echo "Inode 12 has wrong i_blocks. Fix? no" > /tmp/x4.more; ext4_check /dev/null || : > /tmp/x4.b )
c "an old Android's image with unset padding is accepted, one with a real fault is not" '[ -e /tmp/x4.a ] && [ -e /tmp/x4.b ]'; rm -rf /tmp/x4*
# the line in its security rules, for a system without a metadata partition too
( . /system/bin/rb-img.sh; LOG=/tmp/lb.log; B=/rb/bin; BB=/rb/bin/busybox; say() { echo "$*" >> /tmp/lb.say; }; fail() { say "fail $*"; exit 1; }; run() { "$@" 2>/dev/null; }; fs_of() { blkid -o value -s TYPE $1; }; ext4_check() { :; }
  eval "$(sed -n '/^labels_add() {/,/^}/p' /system/bin/rb-do.d/install-item.sh)"; truncate -s 8M /tmp/lb.img; mke2fs -q -F -t ext4 /tmp/lb.img; l=$(losetup -f); losetup $l /tmp/lb.img; mkdir -p /tmp/lbm; mount -t ext4 $l /tmp/lbm; mkdir -p /tmp/lbm/etc/selinux; echo "/dev/x u:object_r:x:s0" > /tmp/lbm/etc/selinux/vendor_file_contexts; umount /tmp/lbm
  echo "- i-vendor $l" > /tmp/lb.maps; labels_add /tmp/lb.maps data7 ""; losetup -d $l )
c "an Android without a metadata partition gets its security rule, and is told so" 'grep -q "^ok Android.s security rules know data7 (vendor)" /tmp/lb.say'; cat /tmp/lb.say; rm -rf /tmp/lb*
# an Android that the zip did not name: by its own build.prop
( eval "$(sed -n '/^android_name() {/,/^}/p' /system/bin/rb-do.d/install.sh)"; mkdir -p /tmp/an/system
  echo "ro.build.version.release=7.1.2" > /tmp/an/build.prop; a=$(android_name /tmp/an Android)
  printf 'ro.build.version.release=15\nro.lineage.build.version=22.2\n' > /tmp/an/system/build.prop; b=$(android_name /tmp/an Android)
  : > /tmp/an/system/build.prop; e=$(android_name /tmp/an Android); echo "ro.build.version.release=12" > /tmp/an/system/build.prop; echo "$a|$b|$e|$(android_name /tmp/an "Android 12.1")" > /tmp/an.r )
c "an unnamed Android gets its own name and version" '[ "$(cat /tmp/an.r)" = "Android 7.1.2|LineageOS 22.2|Android|Android 12.1" ]'; rm -rf /tmp/an /tmp/an.r
# the same ROM again (an update keeps its files), another in its place (its partitions made again), one that stops halfway
printf 'zip=/cache/al.zip\nitem=al\nname=Al\nuse=data8 data keep\nuse=md8 meta keep\nmap=system super8\nmap=cust cus8\n' > /tmp/planu
mkdir -p /tmp/am; mount $BY/data8 /tmp/am && echo mine > /tmp/am/mine; umount /tmp/am; tb=$(sgdisk -p /dev/block/$RBDISK | sha256sum)
mkdir -p /tmp/bz; ( cd /tmp/bz; unzip -qo /cache/al.zip; printf '\n# by-name/userdata\n' >> META-INF/com/google/android/update-binary; bsdtar --format zip -cf /cache/ud.zip * ); rm -rf /tmp/bz; sed 's#^zip=.*#zip=/cache/ud.zip#' /tmp/planu > /tmp/planud
RB_REPLACE=1 RB_AS_DEVICE=1 t "  one whose installer opens userdata too: its own data partition" $D install-zip /tmp/planud; rm -f /cache/ud.zip
RB_REPLACE=1 RB_AS_DEVICE=1 t "  an update of it, in its own partitions" $D install-zip /tmp/planu; mount -o ro $BY/data8 /tmp/am; c "  its files are still there, the table as it was" 'grep -q mine /tmp/am/mine && [ "$tb" = "$(sgdisk -p /dev/block/$RBDISK | sha256sum)" ]'; umount /tmp/am
printf 'zip=/cache/al.zip\nitem=al\nname=Bl\ndisk=%s\ndelete=super8\ndelete=data8\ndelete=cus8\ndelete=md8\nnew=super9 25165824 none sys\nmap=system super9\nnew=cus9 16777216 none other\nmap=cust cus9\nnew=md9 16777216 ext4 meta\nnew=data9 rest f2fs-android data\n' $RBDISK > /tmp/planr
RB_REPLACE=1 RB_AS_DEVICE=1 t "  another in its place, partitions made again" $D install-zip /tmp/planr; c "  the old ones gone, the new ones its own, data as its fstab says" '[ ! -e $BY/super8 ] && [ -e $BY/data9 ] && grep -q "^uses=super9:sys,data9:data,md9:meta" $IT/al/item && grep -qx name=Bl $IT/al/item && [ "$(blkid -o value -s TYPE $BY/data9)" = ext4 ]'
sed 's/=super8/=super9/; s/=data8/=data9/; s/=cus8/=cus9/; s/=md8/=md9/; s/super9 25/super8 25/; s/new=super9/new=super8/; s/new=data9/new=data8/; s/new=cus9/new=cus8/; s/new=md9/new=md8/; s/system super9/system super8/; s/cust cus9/cust cus8/' /tmp/planr > /tmp/planx
sed -i 's/^zip=.*/zip=\/cache\/bad.zip/' /tmp/planx; mkdir -p /tmp/bz; ( cd /tmp/bz; unzip -qo /cache/al.zip; printf '#!/system/bin/sh\necho "ui_print no" > /proc/self/fd/$2\nexit 7\n# by-name/system by-name/cust by-name/boot\n' > META-INF/com/google/android/update-binary; bsdtar --format zip -cf /cache/bad.zip * ); rm -rf /tmp/bz
RB_REPLACE=1 RB_AS_DEVICE=1 WANT=no t "  one that stops halfway" $D install-zip /tmp/planx; tail -1 /tmp/rb-op.status | sed "s/^/      /"; c "  no partition of it left behind, no entry that starts nothing" '[ ! -e $BY/super8 ] && [ ! -e $BY/super9 ] && [ ! -e $IT/al ] && ! sgdisk -p /dev/block/$RBDISK | grep -qE "(super|data|cus|md)[89]$"'; c "  it says so" 'tail -1 /tmp/rb-op.status | grep -q "^fail .*taken back.*Bl is gone"'; rm -f /cache/bad.zip
RB_AS_DEVICE=1 t "  a new one after that" $D install-zip /tmp/plana
t "  deleted again" $D delete-item al free; c "  its name is said" "tail -1 /tmp/rb-op.status | grep -q \"^done [^ ].* is deleted\""; c "  its partitions too" '[ ! -e $BY/super8 ] && [ ! -e $BY/cus8 ]'
cp /dt.zip /cache/dt.zip; sed 's/^zip=.*/zip=\/cache\/dt.zip/; s/^item=.*/item=dt/; s/^name=.*/name=Dt/' /tmp/plana > /tmp/pland
RB_AS_DEVICE=1 t "Android with its fstab in the device tree and on vendor" $D install-zip /tmp/pland
c "  every device tree names its partitions" '[ "$(/rb/bin/rb-fdt fstab $IT/dt/boot.img | tr "\n" " ")" = "/vendor cus8 /system super8 " ] && ! grep -aq "by-name/cust" $IT/dt/boot.img'
mkdir -p /tmp/am; mount -o ro $BY/cus8 /tmp/am; c "  vendor's fstab too, and the plan's data is ext4 as that says" 'grep -q "by-name/data8 *[ ]/data" /tmp/am/etc/fstab.al && [ "$(blkid -o value -s TYPE $BY/data8)" = ext4 ] && grep -q "^uses=super8:sys,data8:data,md8:meta.*cus8:sys" $IT/dt/item'; umount /tmp/am
t "  deleted again" $D delete-item dt free
cp /cache/dt.zip /tmp/dt2.zip; mkdir -p /tmp/bz; ( cd /tmp/bz; unzip -qo /tmp/dt2.zip; l=$(losetup -f); losetup $l vendor.new.dat; mkdir -p /tmp/vm; mount -t ext4 $l /tmp/vm; sed -i '/metadata/d' /tmp/vm/etc/fstab.al; umount /tmp/vm; losetup -d $l; bsdtar --format zip -cf /cache/dt.zip * ); rm -rf /tmp/bz /tmp/dt2.zip
RB_AS_DEVICE=1 t "  one that uses no metadata partition" $D install-zip /tmp/pland; c "  the one made for it is still its own" 'grep -q "^uses=.*,md8:meta" $IT/dt/item'
t "  deleted" $D delete-item dt free; c "  with every partition made for it" '! sgdisk -p /dev/block/$RBDISK | grep -qE "(super|data|cus|md)8$"'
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
# a small Linux as an installer zip: ext4 of 40 MiB, a boot image that names its root partition
mkdir -p lx/etc lx/usr lx/home; echo "PARTLABEL=distro / ext4 defaults 0 1" > lx/etc/fstab; echo 'PRETTY_NAME="Small Linux"' > lx/etc/os-release
truncate -s 40M lx.img; mke2fs -q -t ext4 -d lx lx.img || echo "FAIL  no small Linux to test with"
python3 - $R/tmp/lx.zip <<'P'
import struct, sys, zipfile
b = struct.pack('<8s10I16s512s32s1024s', b'ANDROID!', 4096, 0, 2048, 0, 0, 0, 0, 2048, 0, 0, b'', b'console=tty0 root=PARTLABEL=distro rw', b'', b'')
b = b.ljust(2048, b'\0') + bytes(4096) + b'\x1f\x8b'.ljust(2048, b'\0')
u = """#!/system/bin/sh
unzip -p "$3" rootfs.img | dd of=/dev/block/by-name/distro bs=1048576 conv=notrunc && unzip -p "$3" boot.img > /dev/block/by-name/boot
"""
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as z:
    z.writestr('META-INF/com/google/android/update-binary', u); z.writestr('boot.img', b); z.write('lx.img', 'rootfs.img'); z.write('lx/etc/os-release', 'os-release')
P
# an Android without a super partition, for a family name: its installer a program (which holds "/dev/block/dm-", as
# Android's own does), its images block for block; boot.img: a second bootloader, 512 KiB behind it the system's (header v2)
FS='/dev/block/by-name/system /system ext4 ro first_stage_mount\n/dev/block/by-name/cust /vendor ext4 ro first_stage_mount\n/dev/block/by-name/userdata /data ext4 noatime latemount\n/dev/block/by-name/oem /metadata ext4 noatime first_stage_mount\n/dev/block/by-name/persist /mnt/p ext4 ro defaults\n'
mkdir -p as/system/etc/selinux av/etc/selinux ar/system/etc; printf "$FS" | tee av/etc/fstab.al > ar/system/etc/fstab.al; echo ro.build.version.sdk=36 > as/system/build.prop; echo "/dev/block/by-name/x u:object_r:x:s0" | tee as/system/etc/selinux/plat_file_contexts > av/etc/selinux/vendor_file_contexts
truncate -s 20M as.img; mke2fs -q -t ext4 -d as as.img; truncate -s 10M av.img; mke2fs -q -t ext4 -d av av.img; (cd ar; find . | cpio -o -H newc --quiet | gzip) > ar.gz
cat > au.c <<'P'
#include <stdio.h>
#include <stdlib.h>
const char *const volatile keep = "/dev/block/dm-";
int main(int c, char **v) {
    char b[900];
    if (c < 4 || !keep[0]) return 2;
    snprintf(b, sizeof b, "[ \"$(getprop ro.product.device)\" = alfamily ] && cd /dev/block/by-name && unzip -p '%s' system.new.dat | dd of=system bs=1048576 conv=notrunc && "
             "unzip -p '%s' vendor.new.dat | dd of=cust bs=1048576 conv=notrunc && unzip -p '%s' boot.img > boot", v[3], v[3], v[3]);
    return system(b) ? 1 : 0;
}
P
aarch64-linux-gnu-gcc -static -Os -w -o au au.c || echo "FAIL  no test installer"
python3 - $R/al.zip <<'P'
import struct, sys, zipfile
pad = lambda x: x + bytes(-len(x) % 2048)
def img(k, r, d, v):
    h = struct.pack('<8s10I16s512s32s1024s', b'ANDROID!', len(k), 0, len(r), 0, 0, 0, 0, 2048, v, 0, b'', b'androidboot.hardware=al', b'', b'')
    if v == 2: h += struct.pack('<IQIIQ', 0, 0, 1660, len(d), 0)
    return pad(h) + pad(k) + pad(r) + (pad(d) if d else b'')
b = img(b'SECOND' + bytes(3000), b'x', b'', 0).ljust(524288, b'\0') + img(b'\x1f\x8b' + bytes(2998), open('ar.gz', 'rb').read(), b'\xd0\x0d\xfe\xed' + bytes(2996) + b'TREE', 2)
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as z:
    m = 'META-INF/com/google/android/'
    z.write('au', m + 'update-binary'); z.writestr(m + 'updater-script', """assert(getprop("ro.product.device") == "alfamily" || getprop("ro.build.product") == "alfamily" || abort("no"););
block_image_update("/dev/block/bootdevice/by-name/system", package_extract_file("system.transfer.list"), "system.new.dat", "system.patch.dat");
block_image_update("/dev/block/bootdevice/by-name/cust", package_extract_file("vendor.transfer.list"), "vendor.new.dat", "vendor.patch.dat");
package_extract_file("boot.img", "/dev/block/bootdevice/by-name/boot");
""")
    z.writestr('boot.img', b); z.write('as.img', 'system.new.dat'); z.write('av.img', 'vendor.new.dat')
    z.writestr('system.transfer.list', '4\n5120\n0\n0\nnew 2,0,5120\n'); z.writestr('vendor.transfer.list', '4\n2560\n0\n0\nnew 2,0,2560\n')
P
# the same Android as some of 10 to 12 are made: no fstab in the ramdisk, system and vendor in the kernel's device tree
mkdir -p ae; echo x > ae/init; (cd ae; find . | cpio -o -H newc --quiet | gzip) > ae.gz
python3 - $R/al.zip $R/dt.zip <<'P'
import struct, sys, zipfile
pad = lambda x, n: x + bytes(-len(x) % n)
S = {}; names = b''
def nm(n):
    global names
    if n not in S: S[n] = len(names); names += n.encode() + b'\0'
    return S[n]
w = lambda *v: struct.pack('>%dI' % len(v), *v)
def node(n, props, *kids): return w(1) + pad(n.encode() + b'\0', 4) + b''.join(w(3, len(v) + 1, nm(k)) + pad(v.encode() + b'\0', 4) for k, v in props) + b''.join(kids) + w(2)
part = lambda m, p: node(m, [('compatible', 'android,' + m), ('dev', '/dev/block/platform/soc/7824900.sdhci/by-name/' + p), ('type', 'ext4')])
st = node('', [('model', 'al')], node('firmware', [], node('android', [('compatible', 'android,firmware')], node('fstab', [], part('vendor', 'cust'), part('system', 'system'))))) + w(9)
dt = w(0xd00dfeed, 56 + len(st) + len(names), 56, 56 + len(st), 40, 17, 16, 0, len(names), len(st)) + bytes(16) + st + names
k = b'\x1f\x8b' + bytes(2998) + pad(dt, 4) + dt; r = open('ae.gz', 'rb').read()
b = pad(struct.pack('<8s10I16s512s32s1024s', b'ANDROID!', len(k), 0, len(r), 0, 0, 0, 0, 2048, 0, 0, b'', b'androidboot.hardware=al', b'', b''), 2048) + pad(k, 2048) + pad(r, 2048)
i = zipfile.ZipFile(sys.argv[1])
with zipfile.ZipFile(sys.argv[2], 'w', zipfile.ZIP_DEFLATED) as z:
    for n in i.namelist(): z.writestr(n, b if n == 'boot.img' else i.read(n))
P
# a zip with a file over 2 GiB, as a new Python writes it (ZIP64)
python3 -I - $R/tmp/z64.zip <<'P'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED, compresslevel=1) as z:
    z.writestr('META-INF/com/android/metadata', 'post-sdk-level=36\n'); b = bytes(1 << 20)
    with z.open('system.img', 'w', force_zip64=True) as f:
        for i in range(2100): f.write(b)
    z.writestr('last.txt', 'the end\n')
P
# links for partitions made later, as rb-hotplug.sh makes them (the nodes are devtmpfs's, as on the phone)
( while [ -d /sys/class/block/$b ]; do for d in /sys/class/block/$b/${b}p*; do p=$(basename $d); [ -e /dev/block/$p ] || ln -sf /dev/$p /dev/block/$p; done; sleep 0.1; done ) &
ln -sf $L /dev/block/$b
CARD=/dev/$(basename $C) RBDISK=$b timeout 560 chroot $R /rb/bin/busybox sh /tmp/t.sh; kill %1 2>/dev/null
mkdir -p /v/shots; cp $R/tmp/shots/*.png /v/shots/ 2>/dev/null; losetup -d $L $C 2>/dev/null; exit 0
