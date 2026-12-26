# Part of rb-do.sh, which reads it: any zip, its partitions swapped.
# ---- install-zip: any installer zip, with the partitions it writes swapped for the plan's ----
# Plan: zip= item= name= and one map=<name the zip writes> <partition> per partition. boot always goes to a file.
# The zip's installer runs in its own mount namespace where by-name holds only the mapped partitions and boot: a write
# to anything else finds no device and stops the installer. Raw paths (/dev/block/mmcblkX...) are refused up front.
# Afterwards the installed system is adapted to its new partitions (hybris: Sailfish OS and other libhybris ports).
zip_names() {   # zip -> the by-name partitions its install script names, one per line
    for _zs in META-INF/com/google/android/updater-script META-INF/com/google/android/update-binary; do
        $BB unzip -p "$1" $_zs 2>/dev/null | $BB head -c 4000000 | tr -c 'A-Za-z0-9_/.-' '\n' | grep -a 'by-name/' |
            sed 's#.*by-name/##'
    done | grep -E '^[A-Za-z0-9_]+$' | sort -u
}
boot_overlay() {   # in out dir: in's ramdisk + a second gzip cpio of dir's files (the later file wins on unpack)
    _oi=$1; _oo=$2; _od=$3
    _oks=$(u32 $_oi 8); _ors=$(u32 $_oi 16); _oss=$(u32 $_oi 24); _ops=$(u32 $_oi 36)
    [ "$_oss" = 0 ] || fail "the boot image has a second stage: not handled"
    _okp=$(( (_oks + _ops - 1) / _ops ))
    $BB dd if=$_oi bs=$_ops skip=$((1 + _okp)) count=$(( (_ors + _ops - 1) / _ops )) 2>/dev/null | $BB dd bs=1048576 count=$_ors iflag=count_bytes,fullblock 2>/dev/null > $_oo.rd
    ( cd $_od && find . ! -name . | sed 's#^\./##' | $BB cpio -o -H newc 2>/dev/null | $BB gzip -9 ) > $_oo.over
    { cat $_oo.rd; $BB head -c $(( (4 - _ors % 4) % 4 )) /dev/zero; cat $_oo.over; } > $_oo.rd2
    _onrs=$(stat -c %s $_oo.rd2)
    { $BB head -c $((_ops + _okp * _ops)) $_oi; cat $_oo.rd2; $BB head -c $(( (_ops - _onrs % _ops) % _ops )) /dev/zero; } > $_oo
    put32 $_oo 16 $_onrs
    [ "$(u32 $_oo 16)" = $_onrs ] || fail "cannot set the ramdisk size"
    $BB dd if=$_oo bs=$_ops skip=$((1 + _okp)) count=$(( (_onrs + _ops - 1) / _ops )) 2>/dev/null | $BB dd bs=1048576 count=$_ors iflag=count_bytes,fullblock 2>/dev/null |
        cmp -s - $_oo.rd || fail "the new ramdisk does not start with the original"
    rm -f $_oo.rd $_oo.over $_oo.rd2
}
part_by_path() {   # a device path from another system's config -> the GPT name it has on this phone ("" if unknown)
    case "$1" in
    */by-name/*|/dev/disk/by-partlabel/*) echo "${1##*/}" ;;
    /dev/mmcblk*|/dev/block/mmcblk*|/dev/sd*|/dev/block/sd*) name_of "${1##*/}" ;;
    esac
}
map_to() { awk -v n="$1" '$1 == n {print $2; exit}' $w/maps; }
# a data partition, ext4 or f2fs (hybris-boot's init mounts it without a type: the kernel tells which)
mount_data() {   # -o opts dev dir
    for _mt in ext4 f2fs; do run mount -t $_mt -o $2 $3 $4 2>/dev/null && return 0; done
    return 1
}
# Android from before dynamic partitions (7, 8, 9): its boot ramdisk's fstab mounts by-name/system and by-name/userdata.
# Both are pointed at the item's own (same length, space padded, as fstab_patch does), added as a second ramdisk
# archive: the original ramdisk stays byte for byte.
legacy_adapt() {   # boot-in boot-out system-name data-name
    _lw=/tmp/rb-legacy; rm -rf $_lw; mkdir -p $_lw/x
    _lf=$(ramdisk_fstab $1 $_lw/x) || exit 1
    cp $_lw/x/$_lf $_lw/orig
    for _lm in /system:$3 /data:$4; do
        _lp=${_lm%%:*}; _ln=${_lm#*:}; _ld=$(fstab_dev $_lw/orig $_lp)
        [ -n "$_ld" ] || fail "its fstab mounts no by-name partition at $_lp"
        [ ${#_ln} -le ${#_ld} ] || fail "$_ln is longer than $_ld: the name must fit in place"
        _lpad=$(printf "%-${#_ld}s" "$_ln")
        sed -i "s#^\(/dev/block/\([^ \t]*/\)\{0,1\}by-name/\)$_ld\([[:space:]]\)#\1$_lpad\3#" $_lw/x/$_lf
        # its encryption footer or key may name the partition too (encryptable=/forceencrypt=): pointed the same way
        sed -i "s#\(=/dev/block/\([^ \t,]*/\)\{0,1\}by-name/\)$_ld\([,[:space:]]\)#\1$_ln\3#g" $_lw/x/$_lf
    done
    [ "$(fstab_dev $_lw/x/$_lf /system)" = "$3" ] && [ "$(fstab_dev $_lw/x/$_lf /data)" = "$4" ] ||
        fail "its fstab does not point at $3 and $4 after the patch"
    echo "fstab $_lf, patched:" >> $LOG; diff $_lw/orig $_lw/x/$_lf >> $LOG 2>&1
    chmod 640 $_lw/x/$_lf; rm -f $_lw/orig
    boot_overlay $1 $2 $_lw/x
    rm -rf $_lw
}
hybris_adapt() {   # boot-in boot-out data-dev: Sailfish-style rootfs in data's .stowaways/<os>, booted by hybris-boot
    _hb=$1; _ho=$2; _hd=$3; _hm=/tmp/rb-hd
    mkdir -p $_hm; mount_data -o rw $_hd $_hm || fail "cannot mount the data partition"
    _hos=$(ls $_hm/.stowaways 2>/dev/null | head -1); _hr=$_hm/.stowaways/$_hos
    [ -n "$_hos" ] && [ -d $_hr/lib/systemd ] || { umount $_hm; fail "no systemd root file system in .stowaways"; }
    say "ok $_hos root file system: $(du -sm $_hr | cut -f1) MiB"
    # its own partitions are named by label: the SD card's number is not the same under every kernel
    grep -qs 'by-partlabel' $_hr/lib/udev/rules.d/60-persistent-storage.rules ||
        { umount $_hm; fail "its udev makes no /dev/disk/by-partlabel links: cannot name its partitions"; }
    HUSES=""
    for _hu in $_hr/lib/systemd/system/*.mount $_hr/etc/systemd/system/*.mount; do
        [ -f "$_hu" ] || continue
        _hw=$(sed -n 's/^What=//p' "$_hu"); _hn=$(part_by_path "$_hw"); [ -n "$_hn" ] || continue
        _ht=$(sed -n 's/^Where=//p' "$_hu"); _hto=$(map_to "$_hn")
        if [ -n "$_hto" ]; then
            sed -i "s#^What=.*#What=/dev/disk/by-partlabel/$_hto#" "$_hu"
            say "ok $_ht: $_hw ($_hn) -> $_hto"; HUSES="$HUSES,$_hto:sys"
        else
            [ -e $BYNAME/$_hn ] || { umount $_hm; fail "$_ht mounts $_hw ($_hn), which this phone does not have"; }
            if [ "$(class_of $_hn)" = identity ] && ! sed -n 's/^Options=//p' "$_hu" | tr , '\n' | grep -qx ro; then
                sed -i 's/^Options=\(.\)/Options=ro,\1/; s/^Options=$/Options=ro/' "$_hu"
                say "ok $_ht: $_hn holds this phone's identity: mounted read-only"
            else say "ok $_ht: $_hn shared, as it was"; fi
            HUSES="$HUSES,$_hn:fw"
        fi
    done
    sync; umount $_hm || fail "cannot unmount the data partition"
    # hybris-boot's init mounts the data partition from a fixed path: it now finds it by name
    _hw=/tmp/rb-hrd; rm -rf "${_hw:?}"; mkdir -p $_hw/x
    ramdisk_of $_hb $_hw/rd
    ( cd $_hw/x && $BB cpio -i init < ../rd 2>/dev/null )
    grep -q '^mount_stowaways()' $_hw/x/init || fail "the boot image's init is not hybris-boot's (no mount_stowaways)"
    _hdn=$(name_of $_hd)
    awk -v n="$_hdn" '{print} /^mount_stowaways\(\) *\{/ {
        print "    # RobustBoot: the data partition by its name (" n "), on whichever disk it is"
        print "    i=0; while [ $i -lt 20 ]; do for u in /sys/class/block/*/uevent; do"
        print "        if grep -qx \"PARTNAME=" n "\" $u; then DEVNAME=; MAJOR=; MINOR=; . $u"
        print "            [ -b /dev/$DEVNAME ] || mknod /dev/$DEVNAME b $MAJOR $MINOR; DATA_PARTITION=/dev/$DEVNAME; i=99; break; fi"
        print "    done; [ $i = 99 ] || { sleep 1; i=$((i + 1)); }; done"
    }' $_hw/x/init > $_hw/init.new
    grep -q "PARTNAME=$_hdn" $_hw/init.new || fail "cannot patch init"
    mv $_hw/init.new $_hw/x/init; chmod 755 $_hw/x/init
    boot_overlay $_hb $_ho $_hw/x
    rm -rf "${_hw:?}"
    say "ok its init finds /data by the name $_hdn"
}
# A Linux in one partition: its boot image says which by root=PARTLABEL=<name>, its /etc/fstab the same way. Both are
# pointed at the item's own partition, and the file system grows to fill it.
os_name_in() {   # root folder: what the system in it calls itself (PRETTY_NAME; os-release may be a link to the second place)
    _on=""; for _of in $1/usr/lib/os-release $1/etc/os-release; do
        _ox=$(sed -n 's/^PRETTY_NAME="\{0,1\}\([^"]*\)"\{0,1\}$/\1/p' $_of 2>/dev/null | head -1 | tr -cd 'A-Za-z0-9 ._()-'); [ -z "$_ox" ] || _on=$_ox
    done; echo "$_on"
}
linux_root() { img_cmdline $1 | tr ' ' '\n' | sed -n 's/^root=PARTLABEL=\([A-Za-z0-9_-]*\)$/\1/p' | tail -1; }
linux_adapt() {   # boot-in boot-out name-in-the-zip partition
    cp $1 $2; img_set_opt $2 root PARTLABEL=$4
    _ld=$(dev_of $4); _lm=/tmp/rb-lr
    if [ "$(fs_of $_ld)" = ext4 ]; then run $B/resize2fs $_ld || fail "$4: cannot grow the file system"; fi
    mkdir -p $_lm; mount_data -o rw $_ld $_lm || fail "cannot mount $4"
    [ -d $_lm/etc ] && [ -d $_lm/usr ] || { umount $_lm; fail "no Linux system in $4"; }
    [ ! -f $_lm/etc/fstab ] || sed -i "s#^PARTLABEL=$3\([[:space:]]\)#PARTLABEL=$4\1#" $_lm/etc/fstab
    osn=$(os_name_in $_lm)
    say "ok ${osn:-Linux}: $($BB df -m $_lm | awk 'END {print $(NF-2)}') MiB free"
    sync; umount $_lm || fail "cannot unmount $4"
}
op_install_zip() {
    plan=$1
    [ -r "$plan" ] || fail "no plan $plan"
    z=$(plan_get zip $plan); id=$(plan_get item $plan); nm=$(plan_get name $plan)
    say "title Install $(basename "$z") as ${nm:-$id}"
    echo "$id" | grep -qE '^[a-z0-9][a-z0-9-]{0,39}$' || fail "bad item id: $id"
    [ -r "$z" ] || fail "cannot read $z"
    [ -d $ITEMS/$id ] && [ "$RB_REPLACE" != 1 ] && fail "a boot item $id exists already"
    w=/tmp/rb-zitem; rm -rf "${w:?}"; mkdir -p $w

    say "step Reading the zip"
    $BB unzip -p "$z" META-INF/com/google/android/update-binary > $w/update-binary 2>>$LOG
    [ -s $w/update-binary ] || fail "the zip has no installer (META-INF/com/google/android/update-binary)"
    chmod 755 $w/update-binary
    for f in updater-script update-binary; do
        $BB unzip -p "$z" META-INF/com/google/android/$f 2>/dev/null | $BB head -c 4000000 |
            grep -aoE '/dev/block/(mmcblk|sd[a-z]|dm-)[0-9a-z]*' | head -1 | grep -q . &&
            fail "its installer writes a raw device path: not installed into its own partitions"
    done
    zip_names "$z" > $w/names
    say "ok it writes: $(tr '\n' ' ' < $w/names)"
    sed -n 's/^map=//p' $plan > $w/maps
    for n in $(cat $w/names); do
        [ $n = boot ] && continue
        [ -n "$(map_to $n)" ] || fail "the zip writes $n: the plan gives it no partition (map=$n <partition>)"
    done
    grep -qx boot $w/names || fail "the zip writes no boot image: nothing to start"
    zd_=$(blk "$($BB df -P "$z" 2>/dev/null | awk 'NR == 2 {print $1}')")
    while read -r from to; do   # its own partition would be erased under it
        [ "$to" != @skip ] && [ -n "$zd_" ] && d=$(dev_of $to) && [ "$(blk $d)" = "$zd_" ] &&
            fail "$(basename "$z") is on $to, which this erases: move it to another storage first (Files). Nothing was changed"
    done < $w/maps
    # partitions: made by the plan, or there already
    plan_parts $plan
    pre_format
    f=$w/by-name; mkdir -p $f
    while read -r from to; do
        [ "$to" = @skip ] && { ln -s /dev/null $f/$from; continue; }   # unticked: written to nowhere
        d=$(dev_of $to) || fail "no partition $to"; guard $d; unmount_dev $d
        ln -s $d $f/$from
    done < $w/maps
    : > $w/boot.out; ln -s $w/boot.out $f/boot
    say "ok $(awk '{printf "%s -> %s  ", $1, $2}' $w/maps)boot -> a file"

    say "step Running the zip's installer"
    say "watch $(disk_of $(dev_of $(awk '$2 != "@skip" {print $2; exit}' $w/maps)))"
    lock_others $(awk '$2 != "@skip" {print $2}' $w/maps)
    run_updater "$z" $f; r=$?
    unlock_parts
    sync
    [ $r = 0 ] || fail "the installer stopped with error $r (see the log)"
    run_extras $f || fail "a queued zip stopped (see the log)"
    [ -s $w/boot.out ] || fail "the installer wrote no boot image"
    say "ok installed"

    say "step Checking its partitions"
    while read -r from to; do
        [ "$to" = @skip ] && continue
        grep -qx "$from" $w/names || { say "ok $to: not written by the zip, not checked"; continue; }
        d=$(dev_of $to); t=$(fs_of $d)
        case $t in
        ext4) ext4_check $d || fail "$to: ext4 check failed" ;;
        f2fs) run $B/fsck.f2fs $d || fail "$to: f2fs check failed" ;;
        erofs) run $B/fsck.erofs $d || fail "$to: erofs check failed" ;;
        *) say "ok $to: ${t:-raw}, not checked" ;;
        esac
    done < $w/maps
    say "ok clean"

    say "step Pointing it at its own partitions"
    dp=$(map_to userdata); [ -n "$dp" ] || dp=$(map_to data)
    ni=$w/new-item; mkdir -p $ni
    kind=""; osn=""
    if [ -n "$dp" ]; then
        mkdir -p /tmp/rb-hd
        mount_data -o ro $(dev_of $dp) /tmp/rb-hd && { [ -d /tmp/rb-hd/.stowaways ] && { kind=hybris; for _sw in /tmp/rb-hd/.stowaways/*; do osn=$(os_name_in $_sw); done; }; umount /tmp/rb-hd; }
    fi
    sp=$(map_to system)
    if [ -z "$kind" ] && [ -n "$sp" ] && [ -n "$dp" ]; then   # Android before dynamic partitions: build.prop at its top
        mkdir -p /tmp/rb-hs
        mount -t ext4 -o ro $(dev_of $sp) /tmp/rb-hs 2>/dev/null &&
            { [ -f /tmp/rb-hs/build.prop ] || [ -f /tmp/rb-hs/system/build.prop ]; } && kind=android
        umount /tmp/rb-hs 2>/dev/null
    fi
    lr=$(linux_root $w/boot.out)
    if [ -z "$kind" ] && [ -n "$lr" ]; then
        lp=$(map_to $lr); [ -n "$lp" ] && [ "$lp" != @skip ] || fail "its boot image starts from $lr, which the plan gives no partition"
        kind=linux; dp=$lp
    fi
    case $kind in
    linux) linux_adapt $w/boot.out $ni/boot.img $lr $lp; uses="$lp:sys"
           say "ok it starts from $lp" ;;
    hybris) hybris_adapt $w/boot.out $ni/boot.img $(dev_of $dp); uses="$dp:data$HUSES" ;;
    android) legacy_adapt $w/boot.out $ni/boot.img $sp $dp; uses="$sp:sys,$dp:data"
             say "ok its fstab mounts $sp as /system and $dp as /data" ;;
    *) fail "the installed system is of a kind RobustBoot cannot point at other partitions yet (known: hybris, Android 9 and older, a Linux with root=PARTLABEL=)" ;;
    esac
    # partitions the plan maps but the system does not mount by name (written by the installer) are its own too
    while read -r from to; do case ",$uses," in *",$to:"*) ;; *) uses="$uses,$to:sys" ;; esac; done < $w/maps
    h=$(sha256sum $ni/boot.img | cut -d' ' -f1)
    disk=$(basename $(dirname $(readlink -f /sys/class/block/$(basename $(dev_of $dp)))))
    case $(cat /sys/block/$disk/device/type 2>/dev/null) in MMC) where="Internal eMMC" ;; SD) where="SD card" ;; *) where="USB drive" ;; esac
    cat > $ni/item <<EOI
name=${nm:-$id}
kind=$kind
kernel=$(kver_of $ni/boot.img)
where=$where (its own partitions)
uses=$uses
sha256=$h
EOI
    [ -z "$osn" ] || echo "os=$osn" >> $ni/item
    store_item $id $ni $h
    boot_too $plan $id
    rm -rf "${w:?}"
    install_finish "${nm:-$id} is a boot item"
}
