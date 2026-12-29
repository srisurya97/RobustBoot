#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here, so any size over 2 GiB came out wrong
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# Builds rb-ui's model from the phone as it is now (run at start and after every action):
#   rb-model.sh > /tmp/rb-model.txt
# Device facts come from /rb/device.env and /rb/partitions.conf (copied from devices/<id>/ into the image).
# Boot items live in /cache/robustboot/items/<id>/: item (key=value lines) and boot.img.
B=/rb/bin
BB=$B/busybox
# Android's toybox, started through its linker, costs ~65 ms a call in recovery; busybox (static) a few ms. These
# text tools are called hundreds of times here: busybox's come first.
BBDIR=/tmp/rb-bb
[ -d $BBDIR ] || { mkdir -p $BBDIR
    for a in cat tr sed awk grep cut sort head tail wc basename dirname ls od readlink stat uniq; do $BB ln -sf $BB $BBDIR/$a; done; }
PATH=$BBDIR:$PATH
# At start (RB_START=1, from rb-ui-start.sh) the splash shows progress: "<percent> <what>" in /tmp/rb-start.status,
# and a line per finding in /tmp/rb-start.log, with the seconds since power-on
stage() { [ -n "$RB_START" ] && echo "$*" > /tmp/rb-start.status; }
slog() { [ -n "$RB_START" ] || return 0; read -r up _ < /proc/uptime; echo "[$up] $*" >> /tmp/rb-start.log; }
. /rb/device.env
. /system/bin/rb-kernel.sh
PCONF=/rb/partitions.conf
ITEMS=/cache/robustboot/items
SET=/cache/robustboot/settings.conf
BK=$STORAGE_SD/RobustBoot-backup

get_set() { v=$(sed -n "s/^$1=//p" $SET 2>/dev/null | tail -1); echo "${v:-$2}"; }
# Partition classes, read once (a grep per partition took seconds): CLS_<name> (- and . as _)
# protected, identity and unknown from rb-part-class.sh (profile + built-in rules; unknown is shown as protected:
# nothing writes it), skip from the profile
eval "$( { sh /system/bin/rb-part-class.sh 2>/dev/null | awk '{ print "c", $1, $2 }'
          awk '$1 == "skip" { for (i = 2; i <= NF; i++) print "s", $i }' $PCONF 2>/dev/null; } |
        awk '{ n = $2; gsub(/[^A-Za-z0-9_]/, "_", n)
               if ($1 == "c") { v = ($3 == "unknown") ? "protected" : $3; if (v != "other") print "CLS_" n "=" v }
               else if (!(n in done)) print "CLS_" n "=skip"; done[n] = 1 }')"
# a profile written for another layout, or partitions it does not explain: shown on the home screen
_unk=$(sh /system/bin/rb-part-class.sh 2>/dev/null | awk '$2 == "unknown" { printf "%s ", $1 }')
_mis=$(sh /system/bin/rb-part-class.sh --missing 2>/dev/null | tr '\n' ' ')
cls() { n=$(echo "$1" | tr -c 'A-Za-z0-9_\n' '_'); eval "c=\${CLS_$n:-normal}"; echo $c; }
[ "$1" = --kver ] || echo "keep=$(awk '$1 == "keep" { for (i = 2; i <= NF; i++) printf "%s ", $i }' $PCONF 2>/dev/null)"   # never deleted
. /system/bin/rb-img.sh
u32() { $BB od -An -tu4 -j"$2" -N4 "$1" 2>/dev/null | tr -d ' \n'; }
u64() { $BB od -An -tu8 -j"$2" -N8 "$1" 2>/dev/null | tr -d ' \n'; }

# Filesystems of every block device, from one blkid (one per partition took most of the start): FS_<dev>
eval "$($B/blkid -s TYPE $(ls -d /dev/block/mmcblk* /dev/block/sd* /dev/block/dm-* 2>/dev/null) 2>/dev/null |
        sed -n 's|^/dev/block/\([A-Za-z0-9_-]*\): .*TYPE="\([^"]*\)".*|FS_\1=\2|p' | tr - _)"
# What a block device holds: its filesystem, else from its first bytes (a boot image, super, nothing)
fs_of() {
    d=$($BB readlink -f "$1"); n=$(echo "${d##*/}" | tr - _)
    eval "t=\${FS_$n:-}"
    [ -n "$t" ] && { echo $t; return; }
    h=$($BB dd if=$d bs=4100 count=1 2>/dev/null | $BB od -An -v -tx1 | tr -d ' \n')
    case $h in 414e44524f494421*) echo "boot image"; return ;; esac
    [ "${h:8192:8}" = 67446c61 ] && { echo super; return; }   # lp metadata geometry magic 0x616c4467 at 4096
    case ${h:0:8192} in *[!0]*) echo unknown ;; *) echo empty ;; esac
}

# Kernel version inside a boot image (Image.gz-dtb or a plain Image)
boot_kver() {
    img=$1; s0=$(img_start $img); ks=$(u32 $img $((s0 + 8))); ps=$(u32 $img $((s0 + 36)))
    [ -n "$ks" ] && [ "$ks" -gt 0 ] || return
    # Unpacking the kernel takes seconds: the answer is kept per image, by the header's id (mkbootimg's checksum of
    # its contents) and kernel size
    id=$($BB od -An -tx1 -j$((s0 + 576)) -N32 "$img" 2>/dev/null | tr -d ' \n')$ks
    kc=/cache/robustboot/kver.cache
    v=$(sed -n "s/^$id //p" $kc 2>/dev/null | head -1)
    [ -n "$v" ] && { echo "$v"; return; }
    v=$(boot_kver_read "$img" "$ks" "$ps" $s0)
    [ -n "$v" ] && [ -d /cache/robustboot ] && { grep -v "^$id " $kc 2>/dev/null | tail -n 20; echo "$id $v"; } > $kc.new &&
        mv $kc.new $kc
    echo "$v"
}
boot_kver_read() {
    img=$1; ks=$2; ps=$3
    $BB dd if=$img bs=$ps skip=$((1 + $4 / ps)) count=$(( (ks + ps - 1) / ps )) 2>/dev/null | $BB dd bs=1048576 count=$ks iflag=count_bytes,fullblock 2>/dev/null > /tmp/rbm.k
    if [ "$($BB od -An -tx1 -N2 /tmp/rbm.k | tr -d ' ')" = 1f8b ]; then $BB gunzip -c /tmp/rbm.k 2>/dev/null; else cat /tmp/rbm.k; fi |
        $BB grep -a -o -m1 'Linux version [^ ]*' | sed 's/^Linux version //'   # grep stops at the first: 10x faster than strings
    rm -f /tmp/rbm.k
}
boot_cmdline() { { $BB dd if=$1 bs=1 skip=64 count=512; $BB dd if=$1 bs=1 skip=608 count=1024; } 2>/dev/null | tr -d '\000'; }   # cmdline + extra_cmdline
# Header id (SHA-1 of kernel + ramdisk + second; the command line is not in it, so RobustBoot's copy in boot keeps
# the id of the recovery image it was made from) and the name field (RobustBoot's version label)
boot_id() { $BB dd if=$1 bs=4 skip=144 count=5 2>/dev/null | $BB od -An -tx1 | tr -d ' \n'; }
boot_label() { $BB dd if=$1 bs=16 skip=3 count=1 2>/dev/null | tr -d '\000'; }
boot_bytes() {
    ks=$(u32 $1 8); rs=$(u32 $1 16); ps=$(u32 $1 36)
    echo $(( ps + (ks + ps - 1) / ps * ps + (rs + ps - 1) / ps * ps ))
}

# f2fs: used bytes from the newer of its two checkpoints (valid_block_count x block size)
f2fs_used() {
    d=$1
    lbs=$(u32 $d $((1024 + 16))); lbps=$(u32 $d $((1024 + 20))); cp=$(u32 $d $((1024 + 76)))
    [ -n "$cp" ] || return
    bs=$((1 << lbs)); a=$((cp * bs)); b=$(((cp + (1 << lbps)) * bs))
    va=$(u64 $d $a); vb=$(u64 $d $b)
    [ "${vb:-0}" -gt "${va:-0}" ] 2>/dev/null && a=$b
    echo $(( $(u64 $d $((a + 16))) * bs ))
}

ext4_used() { echo $(( ($(u32 $1 1028) - $(u32 $1 1036)) << (10 + $(u32 $1 1048)) )); }   # blocks, free blocks, log2 of the block size

[ "$1" = --kver ] && { boot_kver "$2"; exit 0; }

# The OS in boot: its name from its own build.prop (inside super), at every start while boot holds an OS (it was
# read once and kept, so a later install still showed the first one's name); kept in the settings, where
# rb-do.sh install-boot reads it to name the boot item. With RobustBoot in boot the systems are boot items instead.
os_detect() {
    boot_cmdline $BYNAME/boot | grep -q "rb.slot=boot" && return
    n=""; m=/tmp/rbm.sys; mkdir -p $m
    bid=$(boot_id $BYNAME/boot)
    for d in $ITEMS/*/; do   # a system of the menu whose start image was written there: its name in the menu
        [ -n "$bid" ] && [ -f "$d/boot.img" ] && [ "$(boot_id $d/boot.img)" = "$bid" ] && { n=$(sed -n 's/^name=//p' $d/item | head -1); break; }
    done
    for dev in /dev/block/mapper/system /dev/block/mapper/system_a $BYNAME/system; do
        [ -z "$n" ] && [ -e $dev ] && mount -o ro $dev $m 2>/dev/null || continue
        bp=$m/system/build.prop; [ -f $bp ] || bp=$m/build.prop
        v=$(sed -n 's/^ro.lineage.build.version=//p' $bp 2>/dev/null | head -1)
        r=$(sed -n 's/^ro.build.version.release=//p' $bp 2>/dev/null | head -1)
        if [ -n "$v" ]; then n="LineageOS $v"; elif [ -n "$r" ]; then n="Android $r"; fi
        umount $m
    done
    rmdir $m 2>/dev/null
    n=${n:-${OS_NAME_DEFAULT:-Android}}   # not found: no older system's name either
    [ "$n" = "$(get_set os_name "")" ] || { mkdir -p $(dirname $SET); echo "os_name=$n" >> $SET; }
}
os_detect

# ---- the device ----
stage 30 reading the device
echo "# rb-ui model, built on the phone by rb-model.sh $(date '+%F %T')"
echo "device_name=$DEVICE_NAME"
slog "$DEVICE_NAME ($DEVICE_CODENAME), kernel $(uname -r)"
echo "codename=$DEVICE_CODENAME"
# untested: a profile not confirmed on a real phone, or a RobustBoot on another phone than its own (rb-do refuses
# partition writes in both cases)
if [ -n "$DEVICE_DT_COMPATIBLE" ] && [ -r /proc/device-tree/compatible ] &&
   ! tr '\000' '\n' < /proc/device-tree/compatible | grep -qxF "$(echo "$DEVICE_DT_COMPATIBLE" | tr ' ' '\n')"; then echo "devstatus=wrong"
elif [ "$DEVICE_STATUS" = unverified ]; then echo "devstatus=unverified"; fi
echo "kernel=$(uname -r)"
[ -n "$DISPLAY_BACKLIGHT_LED" ] && echo "backlight_led=$DISPLAY_BACKLIGHT_LED"
echo "guard=on"
[ -n "$_unk" ] && echo "parts_unknown=${_unk% }"
[ -n "$_mis" ] && echo "parts_missing=${_mis% }"
echo "byname=$BYNAME"
echo "backup_dir=$BK"
echo "today=$(date +%F)"
echo "time=$(date +%H:%M)"
echo "timezone=$(date +%Z)"
bat=$(k_battery)
echo "battery=$(cat $bat/capacity 2>/dev/null || echo 0)"
[ -n "$bat" ] && [ -r $bat/current_now ] && echo "battery_current=$bat/current_now|$(k_battery_sign)"
[ -n "$bat" ] && echo "battery_file=$bat/capacity"   # the status bar reads it by itself
ls /sys/fs/pstore/console-ramoops* >/dev/null 2>&1 && echo "pstore=Last boot's log saved" || echo "pstore=No log from the last boot"
# A partition a boot item uses is never storage: the recovery mounts the SD card's first partition at the SD path
# whatever it is (after a multi-boot install: another system's own). Unmounted, and a free partition with an ordinary
# filesystem on the same card is used instead, if there is one.
item_part() { cat $ITEMS/*/item 2>/dev/null | sed -n 's/^uses=//p' | tr ',' '\n' | grep -q "^$1:"; }
sd_dev=$(awk -v m="$STORAGE_SD" '$2 == m {print $1; exit}' /proc/mounts)
if [ -n "$sd_dev" ]; then
    sd_pn=$(sed -n 's/^PARTNAME=//p' /sys/class/block/$(basename $(readlink -f $sd_dev))/uevent 2>/dev/null)
    if [ -n "$sd_pn" ] && item_part "$sd_pn"; then
        umount "$STORAGE_SD" 2>/dev/null || umount -l "$STORAGE_SD"
        sd_disk=$(basename "$(dirname "$(readlink -f /sys/class/block/$(basename $(readlink -f $sd_dev)))")")
        for pp in /sys/block/$sd_disk/${sd_disk}p*; do
            [ -e "$pp/partition" ] || continue
            pn=$(sed -n 's/^PARTNAME=//p' $pp/uevent); item_part "$pn" && continue
            d=/dev/block/$(basename $pp); t=$($B/blkid -o value -s TYPE $d 2>/dev/null)
            k_card_fs "$t" && k_mount $t $d "$STORAGE_SD" 2>/dev/null && break
        done
    fi
fi
for k in internal:$STORAGE_INTERNAL:Internal\ storage sd:$STORAGE_SD:SD\ card usb:$STORAGE_USB:USB\ drive; do
    kind=${k%%:*}; r=${k#*:}; path=${r%%:*}; name=${r#*:}
    echo "storage=$name|$path|$kind"
    [ -n "$path" ] && [ $kind = internal ] && echo "storage=Data|/data|data"   # all of userdata, from its top
done
# the other installed Androids' internal storage (rb-do.sh unlock-data)
while IFS='|' read -r od _ _ nm; do
    grep -q " /mnt/rbos/$od " /proc/mounts && echo "storage=$nm storage|/mnt/rbos/$od/media/0|os"
done 2>/dev/null < /tmp/rb-osdata
# Every other partition with files is storage too: on the SD card and USB drives, each partition with an ordinary
# filesystem (not one a system uses) is mounted at /mnt/rb/<name>; on any disk, one mounted from Partitions
# (Mount, /mnt/rb/<name>) is listed. The SD card's and USB drive's first ones are above already.
for bd in /sys/block/mmcblk* /sys/block/sd*; do
    [ -e "$bd" ] || continue
    dk=$(basename $bd)
    case $dk in mmcblk*) [ "$(cat $bd/device/type 2>/dev/null)" = SD ] || continue ;; esac
    for pp in $bd/${dk}*; do
        [ -e "$pp/partition" ] || continue
        d=/dev/block/$(basename $pp)
        grep -qE "^/dev/(block/)?${d##*/} " /proc/mounts && continue   # mounted already (by either name): listed below, or the SD card / USB drive above
        pn=$(sed -n 's/^PARTNAME=//p' $pp/uevent); [ -n "$pn" ] || pn=$(basename $pp)
        item_part "$pn" && continue
        t=$($B/blkid -o value -s TYPE $d 2>/dev/null)
        k_card_fs "$t" && { mkdir -p /mnt/rb/$pn; k_mount $t $d /mnt/rb/$pn 2>/dev/null || rmdir /mnt/rb/$pn; }
    done
done
# what was mounted by hand (Partitions, Mount: rb-do.sh) is listed wherever it is mounted, a system's partition too
{ awk '$2 ~ "^/mnt/rb/[^/]+$" {print $1, $2, substr($2, 9), "-"}' /proc/mounts
  while read -r pn; do
      d=$($BB readlink -f "$BYNAME/$pn" 2>/dev/null); [ -n "$d" ] || continue
      awk -v d="/${d##*/}" -v n="$pn" 'substr($1, length($1) - length(d) + 1) == d {print $1, $2, n, "hand"; exit}' /proc/mounts
  done < /tmp/rb-mounted; } 2>/dev/null | sort -k4,4r | awk '!s[$2]++' | while read -r d m pn by; do
    case $m in "$STORAGE_SD"|"$STORAGE_USB"|/data) continue ;; esac
    [ "$by" = hand ] || ! item_part "$pn" || continue
    pd=$(dirname "$(readlink -f /sys/class/block/$(basename $(readlink -f $d)))")
    case $(basename $pd) in
    mmcblk*) [ "$(cat $pd/device/type 2>/dev/null)" = SD ] && where="SD card" || where="internal" ;;
    *) where="USB drive" ;;
    esac
    echo "storage=$pn ($where)|$m|part"
done
mkdir -p /tmp/rb-sideload; echo "storage=From a computer|/tmp/rb-sideload|pc"   # adb push target (RAM)

# ---- disks and partitions ----
stage 40 reading the partitions
for dsk in /sys/block/mmcblk* /sys/block/sd*; do
    [ -e $dsk ] || continue
    n=$(basename $dsk)
    case $n in *boot*|*rpmb*) continue ;; esac
    bytes=$(( $(cat $dsk/size) * 512 ))
    case $n in
    $(basename $DISK)) label="Internal eMMC" ;;
    mmcblk*) label="SD card" ;;
    *) label="USB drive" ;;
    esac
    echo "disk=$n|$label|$bytes"
    slog "$label: $n, $(( $(cat $dsk/size) / 2097152 )) GiB, $(ls -d $dsk/${n}p* $dsk/${n}[0-9]* 2>/dev/null | wc -l) partitions"
    for p in $dsk/${n}p* $dsk/${n}[0-9]*; do
        [ -e $p/partition ] || continue
        pn=$(basename $p)
        nm=$(sed -n 's/^PARTNAME=//p' $p/uevent)
        t=$(fs_of /dev/block/$pn)
        echo "dpart=$pn|$nm|$(( $(cat $p/start) * 512 ))|$(( $(cat $p/size) * 512 ))|$t"
        # how full it is: what it can give when it is made smaller (userdata: below)
        case $nm:$t in :*|userdata:*) ;;
        *:ext4) echo "fsinfo=$nm|ext4|none|$(ext4_used /dev/block/$pn)" ;;
        *:f2fs) echo "fsinfo=$nm|f2fs|none|$(f2fs_used /dev/block/$pn)" ;; esac
    done
done

# partitions of the internal disk by name, backup-first ones first, skipped (huge) ones last
ls $BYNAME > /tmp/rbm.names
order=$( (for p in $(grep -E '^backup-first' $PCONF | cut -d' ' -f2- ); do grep -qx $p /tmp/rbm.names && echo $p; done
          cat /tmp/rbm.names) | awk '!s[$0]++')
for p in $order; do c=$(cls $p); [ $c = skip ] || echo "part=$p $($BB blockdev --getsize64 $BYNAME/$p) $c"; done
for p in $order; do c=$(cls $p); [ $c = skip ] && echo "part=$p $($BB blockdev --getsize64 $BYNAME/$p) $c"; done
rm -f /tmp/rbm.names

# userdata: filesystem, encryption, how full
ud=$BYNAME/userdata
if [ -e $ud ]; then
    t=$(fs_of $ud); used=0
    [ "$t" = f2fs ] && used=$(f2fs_used $ud)
    meta=none; [ -d /metadata/vold/metadata_encryption ] || [ -n "$OS_METADATA_ENCRYPTION" ] && meta=metadata
    echo "fsinfo=userdata|$t|$meta|${used:-0}"
fi
c=$($BB readlink -f $BYNAME/cache 2>/dev/null)
[ -n "$c" ] && echo "fs_cache=$c|$(fs_of $c)|"

# ---- what boot holds, where RobustBoot runs from ----
stage 65 reading the boot image
case " $(cat /proc/cmdline) " in *" rb.slot=boot "*) echo "booted_from=boot partition" ;; *) echo "booted_from=recovery" ;; esac
bi=$BYNAME/boot
bk=$(boot_kver $bi)   # once: it unpacks the kernel
if boot_cmdline $bi | grep -q "rb.slot=boot"; then
    # boot_holds=robustboot|<boot's label>|same|differs|norecovery|<recovery's label>
    r=$BYNAME/recovery
    if [ "$(boot_cmdline $r)" != "$(cat /rb/own-cmdline.txt 2>/dev/null)" ]; then st=norecovery
    elif [ "$(boot_id $bi)" = "$(boot_id $r)" ]; then st=same
    else st=differs; fi
    echo "boot_holds=robustboot|$(boot_label $bi)|$st|$(boot_label $r)"
else
    os=$(get_set os_name "${OS_NAME_DEFAULT:-Android}")
    echo "boot_holds=os|$os|$bk|$(boot_bytes $bi)"
    echo "bootimg=${OS_ID:-os}|$bi"
    echo "bootuses=${OS_ID:-os}|$OS_PARTS"
fi
echo "os_parts=$OS_PARTS"   # the phone's own system partitions (device.env): Install's "the phone's own partitions"
# this build's label (header name field, also /rb/label.txt) and the recovery partition's: equal = started from it
echo "rb_label=$(cat /rb/label.txt 2>/dev/null)"
[ "$(boot_cmdline $BYNAME/recovery)" = "$(cat /rb/own-cmdline.txt 2>/dev/null)" ] &&
    echo "recovery_label=$(boot_label $BYNAME/recovery)"
# the phone's own super partition (dynamic partitions), as the bootloader names it: items with another one have
# partitions of their own (installed with rb-do.sh install-item)
echo "super_name=$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^androidboot.super_partition=//p' | tail -1)"
for it in $ITEMS/*/item; do
    [ -f "$it" ] || continue
    d=$(dirname $it); id=$(basename $d)
    v() { sed -n "s/^$1=//p" $it | head -1; }
    def=""; [ "$(get_set boot_default "")" = "$id" ] && def=default
    echo "bootentry=$id|$(v name)|$(v kind)|$(v kernel)|$(v where)|$def"
    echo "bootimg=$id|$d/boot.img"
    [ -n "$(v rom)$(v sdk)" ] && echo "bootrom=$id|$(v rom)|$(v sdk)"   # which ROM it is (rb-do.sh item_rom_set)
    [ -n "$(v uses)" ] && echo "bootuses=$id|$(v uses)"
    [ -n "$(v os)" ] && echo "bootos=$id|$(v os)"   # what a Linux calls itself (its os-release)
done
echo "bootmenu_show=$(get_set bootmenu_show always)"
echo "bootmenu_wait=$(get_set bootmenu_wait 30)"
echo "bootmenu_remember=$(get_set bootmenu_remember 1)"
echo "os_name=$(get_set os_name "${OS_NAME_DEFAULT:-Android}")"
echo "recovery_name=RobustBoot"
echo "lock=0"
echo "lock_timeout=60"
echo "boot_kernel=$bk"
slog "boot: $(boot_cmdline $bi | grep -q rb.slot=boot && echo "RobustBoot $(boot_label $bi) ($st)" || echo "$(get_set os_name "${OS_NAME_DEFAULT:-Android}"), kernel $bk")"
rl=$(boot_label $BYNAME/recovery); slog "recovery: RobustBoot ${rl:-(older build, no label)}"

# ---- snapshots (backups): RobustBoot-backup/<id>/SHA256SUMS on every storage ----
stage 85 looking for snapshots
last=""
for w in "SD card:$STORAGE_SD" "Internal storage:$STORAGE_INTERNAL" "USB drive:$STORAGE_USB"; do
    wn=${w%%:*}; root=${w#*:}
    [ -n "$root" ] || continue
    for s in $root/RobustBoot-backup/*/SHA256SUMS; do
        [ -f "$s" ] || continue
        d=$(dirname $s); id=$(basename $d)
        n=0; bytes=0; ident=0
        for f in $(awk '{print $2}' $s); do
            bytes=$((bytes + $(stat -c %s $d/$f 2>/dev/null || echo 0)))
            case $f in *.gz.[0-9]*) continue ;; esac   # a big one's further parts
            p=${f%.gz}; p=${p%.img}; n=$((n + 1))
            [ "$(cls $p)" = identity ] && ident=$((ident + 1))
        done
        echo "snapshot=$id|$wn|$bytes|$n|verified|$ident"
        echo "snapshot_dir=$d"
        last="$id on the $wn"
    done
done
[ -n "$last" ] && echo "last_backup=Backup $last" || echo "last_backup=No backup yet"
slog "snapshots: ${last:-none}"
