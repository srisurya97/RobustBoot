#!/usr/bin/env bash
# test-on-device.sh: prove rb-tools work on the phone's real kernel (docs/workflow/RB-TOOLS.md, "Verification").
#
# Usage: test-on-device.sh <vendor/codename> <adb-serial> <rb-tools-<arch>-<march>.tar.zst>
# Needs root adb (rooted Android or TWRP). It writes ONLY to image files under /data/local/tmp/rbt, attached as
# loop devices; real partitions are only read (blkid, sgdisk -p, fdisk -l).
set -euo pipefail
. "$(dirname "$0")/../lib/device.sh"
rb_load_device "${1:?vendor/codename}"
SERIAL=${2:?serial}; TARBALL=${3:?tarball}
case $TARBALL in *"rb-tools-$RB_TOOLS_ARCH-"*) ;; *) rb_die "$RB_DEVICE_ID needs rb-tools-$RB_TOOLS_ARCH-*, got $TARBALL";; esac
A=(adb -s "$SERIAL")
rb_verify_phone "${A[@]}"
T=/data/local/tmp/rbt
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT

echo "== unpacking and pushing"
tar --zstd -xf "$TARBALL" -C "$WORK" 2>/dev/null || zstd -dc "$TARBALL" | tar -xf - -C "$WORK"
"${A[@]}" shell "rm -rf $T && mkdir -p $T" >/dev/null
"${A[@]}" push "$WORK/rb-tools" "$T/" >/dev/null
"${A[@]}" shell "chmod 755 $T/rb-tools/bin/*"

# Everything below runs on the phone
# The test runs from a file on the phone, not from stdin: tools that read stdin (zstd, bsdcat ...) would
# otherwise swallow the rest of the script
{ echo "DISK=$DISK"; cat <<'DEVICE'
set -u
T=/data/local/tmp/rbt; RB=$T/rb-tools; B=$RB/bin
PASS=0; FAIL=0
ok(){ echo "PASS  $*"; PASS=$((PASS+1)); }
ko(){ echo "FAIL  $*"; FAIL=$((FAIL+1)); }
echo "kernel: $(uname -r)"

echo; echo "== 1. every binary starts (exit 126/127 = can't execute, 132/139/159 = SIGILL/SIGSEGV/SIGSYS)"
for b in $B/*; do
  n=${b##*/}
  case $n in
    busybox) out=$($b --help 2>&1 | head -1);;
    mount|umount|losetup|blkid|lsblk|wipefs|findmnt|partx|hexdump|bsdtar|bsdcpio|bsdcat|bsdunzip|xz|zstd|lz4|bzip2) out=$($b --version 2>&1 | head -1);;
    mke2fs|e2fsck|resize2fs|tune2fs|dumpe2fs|debugfs|e2image|e2freefrag|badblocks) out=$($b -V 2>&1 | head -1);;
    *) out=$($b --help 2>&1 | head -1); [ -z "$out" ] && out=$($b -V 2>&1 | head -1);;
  esac
  rc=$?
  case $rc in 126|127|132|139|159) ko "$n starts (rc=$rc) $out";; *) ok "$n starts: ${out:0:70}";; esac
done

# Helpers for loop-device tests (writes only to image files)
newimg(){ IMG=$T/$1.img; rm -f "$T/$1.img"; dd if=/dev/zero of="$T/$1.img" bs=1048576 count=0 seek=$2 2>/dev/null; }
attach(){ L=$(losetup -f); losetup "$L" "$T/$1.img" || return 1
          case $L in /dev/block/loop*|/dev/loop*) echo "$L";; *) echo "REFUSING non-loop device $L" >&2; return 1;; esac; }
roundtrip(){ # $1 name, $2 fstype, $3 loopdev
  M=$T/mnt_$1; mkdir -p "$M"
  dmesg -c >/dev/null 2>&1
  if ! mount -t "$2" "$3" "$M" 2>"$T/$1.mounterr"; then ko "$1: kernel mount ($(cat $T/$1.mounterr)) dmesg: $(dmesg | tail -2 | tr '\n' '|')"; return 1; fi
  dd if=/dev/urandom of="$M/data.bin" bs=1048576 count=4 2>/dev/null; sync
  h1=$(sha256sum "$M/data.bin" | cut -d' ' -f1); umount "$M"
  # Android's umount detaches the loop device: attach the same image again for the second mount
  h2=-; L2=$(losetup -f); losetup "$L2" "$IMG" && mount -t "$2" "$L2" "$M" && { h2=$(sha256sum "$M/data.bin" | cut -d' ' -f1); umount "$M"; }
  [ "$h1" = "$h2" ] && ok "$1: mkfs → mount on $(uname -r) → write/read" || ko "$1: data mismatch"
}

echo; echo "== 2. format profiles (mkfs with rb-tools, mount with the phone's kernel)"
export MKE2FS_CONFIG=$RB/etc/mke2fs.conf
newimg ext4 64; L=$(attach ext4) && { $B/mke2fs -q -F -t ext4 "$L" && roundtrip ext4-profile ext4 "$L" && $B/e2fsck -fn "$IMG" >/dev/null 2>&1 && ok "ext4-profile: e2fsck clean" || ko "ext4-profile"; losetup -d "$L" 2>/dev/null; }
# The unrestricted default, to show why profiles matter (expected to FAIL to mount on 4.19 if it enables orphan_file)
newimg ext4d 64; L=$(attach ext4d) && { MKE2FS_CONFIG=/nonexistent $B/mke2fs -q -F -t ext4 "$L" 2>/dev/null
  feats=$($B/dumpe2fs -h "$L" 2>/dev/null | grep -i "features:" | head -1)
  mkdir -p $T/mnt_ext4d; if mount -t ext4 "$L" $T/mnt_ext4d 2>/dev/null; then umount $T/mnt_ext4d; echo "INFO  ext4 built-in default mounts on 4.19 ($feats)"; else echo "INFO  ext4 built-in default does NOT mount on 4.19 → the profile is required ($feats)"; fi; losetup -d "$L" 2>/dev/null; }

newimg f2fs 128; L=$(attach f2fs) && { $B/mkfs.f2fs -q -f -O extra_attr,inode_checksum,sb_checksum "$L" >/dev/null && roundtrip f2fs-profile f2fs "$L" && $B/fsck.f2fs "$IMG" >/dev/null 2>&1 && ok "f2fs-profile: fsck.f2fs clean" || ko "f2fs-profile"; losetup -d "$L" 2>/dev/null; }

newimg vfat 64; L=$(attach vfat) && { $B/mkfs.fat -F 32 "$L" >/dev/null && roundtrip vfat vfat "$L" && $B/fsck.fat -n "$IMG" >/dev/null && ok "vfat: fsck.fat clean" || ko "vfat"; losetup -d "$L" 2>/dev/null; }

newimg exfat 64; L=$(attach exfat) && { $B/mkfs.exfat "$L" >/dev/null && roundtrip exfat exfat "$L" && $B/fsck.exfat -n "$IMG" >/dev/null && ok "exfat: fsck.exfat clean" || ko "exfat"; losetup -d "$L" 2>/dev/null; }

# erofs: build an image from a directory, mount read-only, compare content
mkdir -p $T/erofs-src && cp $B/busybox $B/zstd $T/erofs-src/
for z in none lz4hc; do
  rm -f $T/erofs-$z.img
  if [ $z = none ]; then $B/mkfs.erofs $T/erofs-$z.img $T/erofs-src >/dev/null; else $B/mkfs.erofs -zlz4hc $T/erofs-$z.img $T/erofs-src >/dev/null; fi
  L=$(losetup -f); losetup -r "$L" $T/erofs-$z.img; mkdir -p $T/mnt_erofs
  if mount -t erofs -o ro "$L" $T/mnt_erofs 2>$T/erofs.err; then
    cmp $T/mnt_erofs/busybox $B/busybox && ok "erofs-$z: mkfs.erofs → mount on 4.19 → content identical" || ko "erofs-$z content"
    umount $T/mnt_erofs; $B/fsck.erofs $T/erofs-$z.img >/dev/null 2>&1 && ok "erofs-$z: fsck.erofs clean" || ko "erofs-$z fsck"
  else ko "erofs-$z: kernel mount ($(cat $T/erofs.err))"; fi
  losetup -d "$L" 2>/dev/null
done

echo; echo "== 3. archives and compression round trips"
cd $T; mkdir -p arc && cp $B/mke2fs $B/sgdisk arc/
H=$(cat arc/* | sha256sum | cut -d' ' -f1)
for c in zstd xz lz4 bzip2; do
  $B/$c -c $B/mke2fs > x.$c 2>/dev/null && $B/$c -dc x.$c > x.out 2>/dev/null && cmp -s x.out $B/mke2fs && ok "$c round trip" || ko "$c round trip"
done
for fmt in "--zstd -c" "-J -c" "--lz4 -c" "-z -c" "--format zip -c"; do
  rm -rf ex && mkdir ex && $B/bsdtar $fmt -f a.arc arc 2>/dev/null && $B/bsdtar -xf a.arc -C ex 2>/dev/null \
   && [ "$(cat ex/arc/* | sha256sum | cut -d' ' -f1)" = "$H" ] && ok "bsdtar $fmt" || ko "bsdtar $fmt"
done

echo; echo "== 4. read-only inspection of the real disk"
$B/sgdisk -p $DISK >$T/sgdisk.txt 2>&1 && grep -q '^ *1 ' $T/sgdisk.txt && ok "sgdisk -p reads the real GPT ($(grep -c '^ *[0-9]' $T/sgdisk.txt) partitions)" || ko "sgdisk -p"
$B/sfdisk -d $DISK >/dev/null 2>&1 && ok "sfdisk -d (dump the partition table)" || ko "sfdisk -d"
n=$($B/blkid 2>/dev/null | grep -c TYPE=); [ "$n" -gt 0 ] && ok "blkid: $n filesystems recognised" || ko "blkid"
$B/lsblk -b -o NAME,SIZE $DISK >/dev/null 2>&1 && ok "lsblk" || ko "lsblk"
$B/fdisk -l $DISK >$T/fdisk.txt 2>&1 && ok "fdisk -l" || ko "fdisk -l: $(tail -2 $T/fdisk.txt | tr '\n' '|')"

echo; echo "== 5. TWRP's own command lines (twrp-12.1 partition.cpp / partitionmanager.cpp) against rb-tools"
# Each must succeed AND produce a filesystem the 4.19 kernel mounts. Only then may TWRP's name link to rb-tools (rule C5).
blocks(){ echo $(( $(blockdev --getsize64 "$1") / 4096 )); }
twrp(){ # $1 label, $2 fstype to mount, $3 size MB, $4 command template with DEV/BLOCKS
  newimg tw 128; L=$(attach tw) || return
  cmd=$(echo "$4" | sed "s#DEV#$L#g; s#BLOCKS#$(blocks $L)#g")
  if timeout 120 sh -c "$cmd" </dev/null >$T/tw.out 2>&1; then
    if [ "$2" = none ]; then ok "TWRP $1: '$cmd'"; else roundtrip "TWRP $1" "$2" "$L"; fi
  else ko "TWRP $1: '$cmd' rc=$? ($(tail -1 $T/tw.out))"; fi
  losetup -d "$L" 2>/dev/null
}
twrp "format ext4"          ext4 128 "MKE2FS_CONFIG=$RB/etc/mke2fs.conf $B/mke2fs -t ext4 -b 4096 -I 512 DEV BLOCKS"
twrp "format ext4 csum"     ext4 128 "MKE2FS_CONFIG=$RB/etc/mke2fs.conf $B/mke2fs -t ext4 -b 4096 -I 512 -O metadata_csum,64bit,extent DEV BLOCKS"
twrp "repair ext4"          none 128 "$B/mke2fs -q -F -t ext4 DEV && $B/e2fsck -fp DEV"
twrp "resize ext4"          ext4 128 "MKE2FS_CONFIG=$RB/etc/mke2fs.conf $B/mke2fs -q -F -t ext4 DEV 16384 && $B/resize2fs DEV"
twrp "format f2fs"          f2fs 128 "$B/mkfs.f2fs -g android -O project_quota,extra_attr DEV BLOCKS"
twrp "format f2fs casefold" f2fs 128 "$B/mkfs.f2fs -g android -O project_quota,extra_attr -O casefold -C utf8 DEV BLOCKS"
twrp "repair f2fs"          none 128 "$B/mkfs.f2fs -q -f DEV && $B/fsck.f2fs -a DEV"
twrp "format vfat"          vfat 128 "$B/mkfs.fat DEV"
twrp "blkdiscard (busybox)" none 128 "$B/busybox blkdiscard DEV"
twrp "repair vfat"          none 128 "$B/mkfs.fat DEV && $B/fsck.fat -y DEV"
twrp "format exfat (mkexfatfs name)" exfat 128 "$B/mkfs.exfat DEV"
twrp "repair exfat (no args, no tty)" none 128 "$B/mkfs.exfat DEV && $B/fsck.exfat DEV"
twrp "sd partition (sgdisk)" none 128 "$B/sgdisk --zap-all DEV; $B/sgdisk --new=0:0:+64M --change-name=0:'Microsoft basic data' --typecode=0:EBD0A0A2-B9E5-4433-87C0-68B6B72699C7 DEV && $B/sgdisk --new=0:0:-0 --change-name=0:'Linux filesystem' DEV && $B/sgdisk --gpttombr DEV"

echo; echo "== RESULT: $PASS passed, $FAIL failed"
cd /; rm -rf $T/*.img $T/mnt_* $T/arc $T/ex $T/x.* $T/a.arc $T/erofs-src
DEVICE
} > "$WORK/rbt-test.sh"
"${A[@]}" push "$WORK/rbt-test.sh" "$T/" >/dev/null
"${A[@]}" shell -n "sh $T/rbt-test.sh </dev/null" </dev/null | tr -d '\r' | tee "${RESULTS:-/dev/null}"
