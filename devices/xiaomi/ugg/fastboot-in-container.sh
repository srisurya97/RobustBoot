#!/bin/bash
# fastbootd on the simulated phone (the disk of ops-in-container.sh), with Google's own fastboot program over TCP.
# As ops-in-container.sh, with the packages fastboot and android-sdk-libsparse-utils (img2simg) too.
eval "$(sed -n '/^R=/,/^cp \$R\/rb\/devices/p' "$(dirname "$0")/ops-in-container.sh")"
in_() { chroot $R /rb/bin/busybox sh -c "export PATH=/rb/bin:/system/bin; $1"; }
in_ 'sh /system/bin/rb-part-class.sh --apply' >/dev/null; mkdir -p $R/cache /dev/block/mapper
RB_FASTBOOT_MAX=0x2000000 chroot $R /rb/bin/rb-fastbootd tcp 5599 & sleep 1
FB="timeout 120 fastboot -s tcp:127.0.0.1:5599"; BY=/dev/block/by-name
t() { n=$1; w=$2; shift 2; $FB "$@" > /tmp/fb.out 2>&1; r=$?; [ "$w" = no ] && { [ $r != 0 ] && r=0 || r=1; }
      [ $r = 0 ] && echo "ok    $n: $(grep -vE '^(Finished|Sending|OKAY|Warning)' /tmp/fb.out | tail -1 | cut -c1-110)" || { echo "FAIL  $n"; tail -4 /tmp/fb.out; }; }
c() { if eval "$2" >/dev/null 2>&1; then echo "ok      $1"; else echo "FAIL    $1"; fi; }
s() { sha256sum "$@" | cut -c1-64; }
t "getvar product" "" getvar product; t "getvar all" "" getvar all; cp /tmp/fb.out /tmp/all.out
c "partitions listed with sizes" 'grep -q "partition-size:boot:0x4000000" /tmp/all.out'
head -c 20000000 /dev/urandom > raw.img; head -c 8998912 /dev/urandom > small.img
head -c 90112000 /dev/urandom > big.img; t "flash cust 90 MB, cut by the computer" "" flash cust big.img; c "cust is it" '[ "$(head -c 90112000 $BY/cust | s)" = "$(s big.img)" ]'
head -c 1000000 raw.img > m.img; t "flash misc" "" flash misc m.img; c "misc is it" 'cmp -n 1000000 m.img $BY/misc'
for p in sbl1 aboot tz rpm keymaster modemst1 fsg persist devinfo; do b=$(s $BY/$p); t "flash $p refused" no flash $p m.img; c "$p as it was" '[ "$(s $BY/$p)" = "$b" ]'; done
b=$(s $BY/recovery); t "another recovery refused" no flash recovery small.img; c "recovery as it was" '[ "$(s $BY/recovery)" = "$b" ]'
t "erase boot refused" no erase boot; t "erase persist refused" no erase persist; t "too large refused" no flash misc raw.img; t "no such partition" no flash nothere m.img
$FB getvar partition-size:../../../etc/passwd >/tmp/fb.out 2>&1; c "a name with a path refused" 'grep -q FAILED /tmp/fb.out'; t "a command in a name refused" no erase 'x;touch /tmp/evil'; c "nothing ran" '[ ! -e $R/tmp/evil ]'
in_ 'rb-lp init $(readlink -f /dev/block/by-name/system) system' >/dev/null
# neighbours, mapped, as on a phone with a system: nothing below may change them
t "neighbour aa_first" "" create-logical-partition aa_first 8388608; t "neighbour zz_last" "" create-logical-partition zz_last 8388608
nb() { in_ 'rb-lp dump /dev/block/by-name/system' | grep -E '^(part|extent) (aa_first|zz_last) ' ; }; nb > /tmp/nb.was
c "both neighbours are there" '[ $(grep -c ^part /tmp/nb.was) = 2 ]'
t "create vendor_x 40 MiB" "" create-logical-partition vendor_x 41943040; t "it is logical" "" getvar is-logical:vendor_x; c "yes" 'grep -q "is-logical:vendor_x: yes" /tmp/fb.out'
t "flash vendor_x" "" flash vendor_x small.img; in_ 'rb-lp map /dev/block/by-name/system' >/dev/null; c "vendor_x is it" 'cmp -n 8998912 small.img $R/dev/block/mapper/vendor_x || cmp -n 8998912 small.img /dev/block/mapper/vendor_x'
t "resize vendor_x" "" resize-logical-partition vendor_x 62914560; t "too big for super" no resize-logical-partition vendor_x 901120000
img2simg small.img sp.img 2>/dev/null && { t "flash a sparse image" "" flash vendor_x sp.img; }
t "delete vendor_x" "" delete-logical-partition vendor_x; $FB getvar partition-size:vendor_x >/tmp/fb.out 2>&1; c "it is gone" 'grep -q FAILED /tmp/fb.out'
t "delete one that is not there" no delete-logical-partition nothere
nb > /tmp/nb.now; c "the neighbours are as they were" 'cmp /tmp/nb.was /tmp/nb.now'
ln -s 1 $R/tmp/rb-op.lock; t "busy phone refuses" no flash misc m.img; grep -i 'remote' /tmp/fb.out | head -1; rm -f $R/tmp/rb-op.lock
t "erase cust" "" erase cust; t "erase userdata" "" erase userdata; t "unknown command" no oem unlock
cat $R/tmp/rb-fastbootd.log | tail -6; kill %1; umount -l $R/data 2>/dev/null
in_ 'for d in $(rb-lp dm-list | cut -d" " -f1); do rb-lp dm-remove $d; done' >/dev/null 2>&1; losetup -d $L $C
