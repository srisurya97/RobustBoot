# Part of rb-do.sh, which reads it: Ubuntu Touch archives.
# ---- Ubuntu Touch: UBports' signed system-image archives into a boot item's own partitions ----
# As UBports' recovery applies them (its system-image-upgrader, with systempart=): keys checked from the archive-master
# key RobustBoot carries down to image-signing; every archive checked; system/ unpacked into the item's system partition
# (ext4, made fresh), data/ into its data partition; partitions/boot.img kept as the item's boot image, told its
# partitions by systempart= and datapart=. partitions/recovery.img is never written: RobustBoot stays the recovery.
UBKEYS=/rb/keys
sysimg_first() { for f in "$@"; do [ -f "$f" ] && { echo "$f"; return 0; }; done; return 1; }
sysimg_keyring() {   # type file signer: a keyring from the folder, checked by its signer, into $w/keys/<type>.gpg
    [ -f "$2" ] && [ -f "$2.asc" ] || fail "missing the $1 keyring ($(basename "$2") and its .asc): download it with the archives"
    [ -z "$3" ] || $B/gpgv -q --ignore-time-conflict --homedir $w/keys --keyring $w/keys/$3.gpg "$2.asc" "$2" 2>>$LOG ||
        fail "$(basename "$2") is not signed by the $3 key: not installed"
    rm -rf $w/k; mkdir -p $w/k
    $B/xz -dc "$2" | $BB tar -x -C $w/k keyring.json keyring.gpg 2>>$LOG || fail "cannot read the $1 keyring"
    grep -q "\"type\": *\"$1\"" $w/k/keyring.json || fail "$(basename "$2") is not a $1 keyring"
    exp=$(sed -n 's/.*"expiry": *\([0-9]*\).*/\1/p' $w/k/keyring.json)
    [ -z "$exp" ] || [ "$exp" -gt "$(date +%s)" ] || fail "the $1 keyring has expired: download a new one"
    mv $w/k/keyring.gpg $w/keys/$1.gpg
}
sysimg_signed() {   # archive: signed by image-signing or device-signing, and not by a blacklisted key
    [ -f "$1.asc" ] || fail "$(basename "$1") has no signature (.asc)"
    [ -f $w/keys/blacklist.gpg ] && $B/gpgv -q --ignore-time-conflict --homedir $w/keys --keyring $w/keys/blacklist.gpg \
        "$1.asc" "$1" 2>/dev/null && fail "$(basename "$1") is signed by a blacklisted key"
    for k in image-signing device-signing; do
        [ -f $w/keys/$k.gpg ] && $B/gpgv -q --ignore-time-conflict --homedir $w/keys --keyring $w/keys/$k.gpg \
            "$1.asc" "$1" 2>>$LOG && return 0
    done
    fail "$(basename "$1") is not signed by UBports: not installed"
}
plan_role() {   # plan role: the partition the plan gives this role (use=<p> <role> ... or new=<p> <size> <fs> <role>)
    sed -n "s/^use=\([^ ]*\) $2 .*/\1/p; s/^new=\([^ ]*\) [^ ]* [^ ]* $2\( after=[^ ]*\)\{0,1\}\$/\1/p" $1 | head -1
}
op_install_sysimg() {
    plan=$1
    [ -r "$plan" ] || fail "no plan $plan"
    pkg=$(plan_get pkg $plan); id=$(plan_get item $plan); nm=$(plan_get name $plan)
    [ -n "$id" ] && [ -f "$pkg" ] || fail "the plan needs pkg= (the device archive) and item="
    say "title Install Ubuntu Touch"
    d0=$(dirname "$pkg"); w=/tmp/rb-sysimg
    rm -rf "${w:?}"; mkdir -p $w/keys $w/root; chmod 700 $w/keys

    say "step Checking the signatures"
    ub=$(sysimg_first "$d0"/ubports-*.tar.xz) || fail "no ubports-*.tar.xz next to $(basename "$pkg")"
    ver=$(sysimg_first "$d0"/version-*.tar.xz) || fail "no version-*.tar.xz next to $(basename "$pkg")"
    kr=$(sysimg_first "$d0"/keyring-*.tar.xz) || kr=""
    kd=$d0; [ -f "$d0/gpg/image-master.tar.xz" ] && kd=$d0/gpg
    sysimg_keyring archive-master $UBKEYS/ubports-archive-master.tar.xz ""
    sysimg_keyring image-master $kd/image-master.tar.xz archive-master
    sysimg_keyring image-signing $kd/image-signing.tar.xz image-master
    [ -f $kd/blacklist.tar.xz ] && sysimg_keyring blacklist $kd/blacklist.tar.xz image-master
    [ -f $kd/device-signing.tar.xz ] && sysimg_keyring device-signing $kd/device-signing.tar.xz image-signing
    for f in "$ub" "$pkg" $kr "$ver"; do sysimg_signed "$f"; done
    say "ok signed by UBports: $(for f in "$ub" "$pkg" $kr "$ver"; do printf '%s ' "$(basename "$f" | cut -c1-20)"; done)"
    $B/xz -dc "$ver" | $BB tar -xO system/etc/system-image/channel.ini 2>/dev/null | grep -E "^(channel|build_number|version_detail):" >> $LOG

    plan_parts $plan
    sp=$(plan_role $plan sys); dp=$(plan_role $plan data)
    sd=$(dev_of "$sp") || fail "no system partition in the plan"; guard $sd
    dd_=$(dev_of "$dp") || fail "no data partition in the plan"; guard $dd_
    grep -q "^use=$sp sys ext4\$" $plan || grep -qE "^new=$sp [^ ]+ ext4 sys( after=[^ ]+)?\$" $plan || fail "the plan must make $sp ext4 (a full image)"
    for x in $sd $dd_; do unmount_dev $x; done
    [ "$($B/blkid -s TYPE -o value $dd_)" = ext4 ] || fail "$dp is not ext4: format it in the plan"
    mkdir -p $w/root/system $w/root/data
    run mount -t ext4 $sd $w/root/system || fail "cannot mount $sp"
    run mount -t ext4 $dd_ $w/root/data || { umount $w/root/system; fail "cannot mount $dp"; }
    say "watch $(disk_of $sd)"
    for f in "$ub" "$pkg" $kr "$ver"; do
        say "step Unpacking $(basename "$f" | cut -c1-24)"
        $B/xz -dc "$f" | $B/bsdtar -x -p --numeric-owner -C $w/root -f - 2>>$LOG ||
            { umount $w/root/data; umount $w/root/system; fail "cannot unpack $(basename "$f")"; }
        rm -f $w/root/removed
    done
    say "ok $($BB df -mP $w/root/system | awk 'NR==2 {print $3}') MiB in $sp"

    # the Android container's partitions (its fstab, in the Android system image): the item uses them, read as
    # firmware; RobustBoot does not change how the container mounts them
    fw=""
    si=$w/root/system/var/lib/lxc/android/system.img
    if [ -f $si ]; then
        mkdir -p $w/ar
        $B/debugfs -R "dump /boot/android-ramdisk.img $w/ar.img" $si >>$LOG 2>&1
        ( cd $w/ar && { $BB gzip -dc ../ar.img 2>/dev/null || cat ../ar.img; } | $BB cpio -i 'fstab*' 2>/dev/null )
        fw=$(cat $w/ar/fstab* 2>/dev/null | awk '$1 ~ /by-name\// && $3 != "emmc" && $2 != "/system" && $2 != "/data" {n=$1; sub(/.*\//, "", n); print n}' | sort -u)
    fi
    # first start, as UBports' recovery leaves it: ADB if asked, 5% kept for root (Ubuntu Touch makes its own swap)
    if [ "$(plan_get adb $plan)" = 1 ]; then
        mkdir -p $w/root/data/android-data/property; chmod 700 $w/root/data/android-data/property
        printf 'mtp,adb' > $w/root/data/android-data/property/persist.sys.usb.config
        chmod 600 $w/root/data/android-data/property/persist.sys.usb.config
        touch $w/root/data/.adb_onlock
        say "ok ADB on (developer mode), also when locked"
    fi
    touch $w/root/data/.last_update
    sync
    run umount $w/root/data; run umount $w/root/system
    run $B/tune2fs -m 5 $dd_

    say "step Its boot image"
    bi=$w/root/partitions/boot.img
    [ -s $bi ] || fail "the device archive has no partitions/boot.img"
    img_set_opt $bi systempart /dev/disk/by-partlabel/$sp
    img_set_opt $bi datapart /dev/disk/by-partlabel/$dp
    rm -f $w/root/partitions/recovery.img
    say "ok systempart=$sp datapart=$dp; its recovery.img is not written (RobustBoot stays the recovery)"
    ni=$w/item; mkdir -p $ni; cp $bi $ni/boot.img
    h=$(sha256sum $ni/boot.img | cut -d' ' -f1)
    uses="$sp:sys,$dp:data"; for p in $fw; do [ -e $BYNAME/$p ] && uses="$uses,$p:fw"; done
    case $(cat /sys/block/$(disk_of $sd)/device/type 2>/dev/null) in MMC) where="Internal eMMC" ;; SD) where="SD card" ;; *) where="USB drive" ;; esac
    cat > $ni/item <<EOI
name=${nm:-Ubuntu Touch}
kind=ubuntu-touch
kernel=$(kver_of $ni/boot.img)
where=$where (its own partitions)
uses=$uses
sha256=$h
EOI
    store_item $id $ni $h
    boot_too $plan $id
    rm -rf "${w:?}"
    say "done ${nm:-Ubuntu Touch} is installed and in the boot menu"
}
