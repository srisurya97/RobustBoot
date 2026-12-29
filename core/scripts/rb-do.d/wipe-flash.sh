# Part of rb-do.sh, which reads it: RobustBoot in boot / flash, format, wipe.
# ---- commands ----
# RobustBoot is in boot: a boot image meant for the system there goes to the system's boot item, which is what starts
flash_os_boot() {   # file
    id=$(get_setting boot_default); nm=$(sed -n 's/^name=//p' $ITEMS/$id/item 2>/dev/null)
    [ -n "$id" ] && [ -n "$nm" ] || fail "RobustBoot is in boot and no system is in its menu: nothing to give this image to"
    say "step Giving it to $nm (RobustBoot stays in boot)"
    item_boot_set "$1" $id
    say "done $nm starts with $(basename "$1") from now on; RobustBoot stays in boot"
}
item_boot_set() {   # boot image, item id: checked, then in place of the old one in a single step
    n=$(img_bytes "$1"); d_=$ITEMS/$2
    first "$1" $n > $d_/boot.img.new && sync || { rm -f $d_/boot.img.new; fail "cannot keep the boot image (is /cache full?)"; }
    h=$(sha256sum $d_/boot.img.new | cut -d' ' -f1)
    [ "$(sha_first "$1" $n)" = "$h" ] || { rm -f $d_/boot.img.new; fail "the copy differs"; }
    sed "s/^sha256=.*/sha256=$h/; s/^kernel=.*/kernel=$(kver_of $d_/boot.img.new)/" $d_/item > $d_/item.new
    mv $d_/boot.img.new $d_/boot.img && mv $d_/item.new $d_/item && sync
    say "ok kept: $((n / 1048576)) MiB, kernel $(sed -n 's/^kernel=//p' $d_/item), sha256 ${h%${h#????????????}}"
}
op_flash() {   # any image to any ordinary partition: what does not fit together is said (rb-ui warns first), not refused
    f=$1; p=$2
    fn=$(basename "$f"); [ -z "$SIDE" ] || fn="the image from the computer"
    say "title Flash $fn to $p"
    [ -r "$f" ] || fail "cannot read $f"
    [ -s "$f" ] || fail "$(basename "$f") is empty: the copy or download did not finish"
    d=$(dev_of "$p") || fail "no partition $p"
    guard $d
    sparse=""; sz=$(stat -c %s "$f"); psz=$(size_of $d)
    if [ "$($B/busybox od -An -tx4 -N4 "$f" | tr -d ' ')" = "ed26ff3a" ]; then
        sparse=1; sz=$($B/rb-simg size "$f" 2>>$LOG) || fail "$fn is a damaged sparse image"
    fi
    [ "$sz" -le "$psz" ] || fail "$fn is $sz bytes${sparse:+ unpacked}, $p only $psz"
    # from the computer: into memory first where it fits, so that a cable pulled out changes nothing on the partition
    if [ -n "$SIDE" ] && [ $(($(stat -c %s "$f") / 1024 * 2 + 262144)) -lt "$(sed -n 's/^MemAvailable: *\([0-9]*\).*/\1/p' /proc/meminfo)" ]; then
        say "step Reading it from the computer"
        cat "$f" > /tmp/rb-side.img && [ "$(stat -c %s /tmp/rb-side.img)" = "$(stat -c %s "$f")" ] || fail "the computer stopped sending: nothing was written"
        f=/tmp/rb-side.img
    fi
    magic=$($BB dd if="$f" bs=8 count=1 2>/dev/null | tr -d '\000'); whole=1
    [ "$magic" = "ANDROID!" ] && [ "$(img_bytes "$f")" -gt "$sz" ] && whole=""
    if [ "$(name_of $d)" = boot ] && is_rb_boot $d && [ "$magic" = "ANDROID!" ]; then
        if [ "$(img_cmdline "$f")" = "$(cat /rb/own-cmdline.txt)" ]; then flash_rb_boot "$f" $d; return; fi
        [ -n "$whole" ] && [ -f "$ITEMS/$(get_setting boot_default)/item" ] && { flash_os_boot "$f"; return; }
    fi
    case $(name_of $d) in boot|recovery)
        if [ "$magic" != "ANDROID!" ]; then say "ok note: not a boot image, $p will not start with it"
        elif [ -z "$whole" ]; then say "ok note: the image is cut short, $p will not start with it"; fi ;;
    esac
    say "step Checking the file"
    want=$(sha256sum "$f" | cut -d' ' -f1)
    say "ok checked sha256 ${want%${want#????????????}}"
    unmount_dev $d
    if [ -n "$sparse" ]; then
        say "step Unpacking and writing $((sz / 1048576)) MiB, then comparing"
        run $B/rb-simg write "$f" $d || fail "$(tail -1 $LOG)"
        say "ok written and read back"
        say "done $p now holds $fn (unpacked)"
        return
    fi
    say "step Writing $((sz / 1048576)) MiB"
    copy if="$f" of=$d bs=1048576 conv=fsync || fail "write failed (see the log)"
    sync
    say "ok written"
    say "step Reading it back"
    echo 3 > /proc/sys/vm/drop_caches
    got=$(sha_of_dev $d $sz)
    [ "$got" = "$want" ] || fail "read back differs: $got"
    say "ok read back, same sha256"
    say "done $p now holds $fn"
}
flash_rb_boot() {   # RobustBoot's own image over the RobustBoot in boot: with the marker that makes it the boot menu
    say "step Updating RobustBoot in boot"
    first "$1" $(img_bytes "$1") > /tmp/rb-self.img && img_set_cmdline /tmp/rb-self.img "$(cat /rb/own-cmdline.txt) rb.slot=boot"
    write_verify /tmp/rb-self.img $2; rm -f /tmp/rb-self.img
    say "done RobustBoot in boot was updated from $fn"
}

# a formatted partition's old files are gone: so are the keys kept for them
saved_drop() { _sp=$(name_of "$1"); [ -z "$_sp" ] || sh /system/bin/rb-saved.sh drop "$_sp" 2>/dev/null; return 0; }
mkfs_on() {   # device fs [label]
    d=$1; fs=$2; l=$3; saved_drop $d
    # No discard: this eMMC discards about 512 MiB per 5 minutes (a 24 GiB userdata would take hours), so mkfs is told
    # not to (f2fs -t 0, ext4 nodiscard). The filesystem marks the space free either way.
    case $fs in
    ext4)  run $B/mke2fs -F -q -E nodiscard,lazy_itable_init=1,lazy_journal_init=1 -t ext4 ${l:+-L "$l"} $d ;;
    f2fs)  run $B/mkfs.f2fs -f -q -t 0 -O extra_attr,inode_checksum,sb_checksum ${l:+-l "$l"} $d ;;
    f2fs-android)   # userdata for Android with file-based encryption and quotas, as Android's own make_f2fs -g android
           run $B/mkfs.f2fs -f -q -t 0 -g android -O encrypt,extra_attr,inode_checksum,sb_checksum,quota,project_quota \
               ${l:+-l "$l"} $d ;;
    vfat)  run $B/mkfs.fat -F 32 ${l:+-n "$l"} $d ;;
    exfat) run $B/mkfs.exfat ${l:+-L "$l"} $d ;;
    *) fail "unknown filesystem $fs" ;;
    esac
}
check_mount() {   # device fs: mount it, write and read a file, unmount (proves the 4.19 kernel can use it)
    m=/tmp/rb-mnt.$$; mkdir -p $m
    t=$2; [ "$t" = f2fs-android ] && t=f2fs
    run mount -t $t $1 $m || { rmdir $m; return 1; }
    echo robustboot > $m/.rb-check && [ "$(cat $m/.rb-check)" = robustboot ]; r=$?
    rm -f $m/.rb-check; run umount $m; rmdir $m
    return $r
}
self_part() {   # boot and recovery start the phone: wiped or formatted only after the screen's warning (RB_SELF_OK=1); never
    # deleted or resized ("table"): the bootloader looks for them, and a hole in the table bricked a phone
    case $1 in boot|recovery) ;; *) return 0 ;; esac
    [ "$2" = table ] && fail "$1 cannot be deleted or resized: the phone's bootloader needs it, and could not start without it"
    [ "$RB_SELF_OK" = 1 ] || fail "$1 is what starts the phone: confirm it on the screen (or set RB_SELF_OK=1)"
}
# A card or drive that was in use as a storage is one again after a format or repair
storage_was() { _sw=$(mnt_of $1); case " $(sed -n 's/^STORAGE_[A-Z]*=//p' /rb/device.env | tr -d '"' | tr '\n' ' ')" in *" $_sw "*) [ -n "$_sw" ] ;; *) _sw="" ;; esac; }
storage_again() { [ -z "$_sw" ] || { run k_mount $(fs_of $1) $1 $_sw && say "ok mounted at $_sw again"; }; }
op_format() {
    p=$1; fs=$2; l=$3
    say "title Format $p as $fs"; self_part "$p"
    d=$(dev_of "$p") || fail "no partition $p"
    guard $d
    [ "$(class_of "$(name_of $d)")" = identity ] && fail "refused: identity partitions are never formatted"
    storage_was $d; unmount_dev $d
    say "step Making the filesystem"
    mkfs_on $d $fs "$l" || fail "mkfs failed (see the log)"
    say "ok $fs on $(basename $d), $(( $(size_of $d) / 1048576 )) MiB"
    say "step Checking it mounts"
    check_mount $d $fs || fail "the new filesystem does not mount"
    say "ok mounts, a file written and read back"
    storage_again $d
    say "done $(basename $p) is an empty $fs filesystem"
}

op_wipe_cache() {
    say "title Wipe cache"
    wipe_cache_keep
    say "done cache is empty (RobustBoot's settings and boot items kept)"
}
wipe_cache_keep() {   # format /cache with the filesystem it has, keeping /cache/robustboot
    d=$(dev_of cache) || fail "no cache partition"
    guard $d
    keep=/tmp/rb-cache-keep; rm -rf $keep
    say "step Keeping RobustBoot's own files"
    if grep -q " /cache " /proc/mounts && [ -d /cache/robustboot ]; then cp -a /cache/robustboot $keep || fail "copy failed"; fi
    say "ok $(du -sk $keep 2>/dev/null | cut -f1 || echo 0) KiB kept"
    unmount_dev $d
    f=$(fs_of $d); case $f in f2fs) ;; *) f=ext4 ;; esac
    say "step Formatting"
    mkfs_on $d $f || fail "mkfs failed"
    say "ok $f"
    run mount -t $f $d /cache || fail "cannot mount the new cache"
    [ -d $keep ] && { cp -a $keep /cache/robustboot || fail "could not put RobustBoot's files back"; rm -rf $keep; }
    say "ok mounted again"
}
op_wipe_dalvik() {
    say "title Wipe the ART cache"
    grep -q " /data " /proc/mounts || fail "/data is not mounted (locked)"
    rm -rf /data/dalvik-cache /cache/dalvik-cache /data/system/package_cache
    sync; say "done the ART cache is rebuilt at the next start (it takes longer once)"
}

empty_dir() {   # a mount point (or a folder of /data): everything in it goes, itself stays
    [ -n "$1" ] && [ "$1" != / ] && [ -d "$1" ] || return 1
    $BB find "$1" -mindepth 1 -maxdepth 1 -exec rm -rf {} + >> $LOG 2>&1
}
op_wipe_list() {   # advanced wipe, TWRP's options: dalvik cache data internal sd usb
    say "title Advanced wipe"; IN_LIST=1
    . /rb/device.env
    for w_ in "$@"; do case $w_ in dalvik|cache|data|internal|sd|usb) ;; *) fail "cannot wipe $w_" ;; esac; done
    # internal is everything in /data (apps, settings, the user's files): a new, empty one, which also works when the old one
    # does not open. It includes data, the ART cache and /cache
    case " $* " in *" internal "*) all=1 ;; *) all="" ;; esac
    for w_ in sd usb internal dalvik data cache; do
        case " $* " in *" $w_ "*) ;; *) continue ;; esac
        case $w_ in dalvik|data|cache) [ -z "$all" ] || continue ;; esac
        case $w_ in
        internal) op_wipe_data ;;
        dalvik) case " $* " in *" data "*) ;; *) op_wipe_dalvik ;; esac ;;   # part of data
        cache) op_wipe_cache ;;
        data) op_wipe_android ;;
        sd|usb) [ $w_ = sd ] && { m=$STORAGE_SD; nm="The SD card"; } || { m=$STORAGE_USB; nm="The USB drive"; }
            say "step $nm"
            grep -q " $m " /proc/mounts || fail "$nm is not mounted"
            empty_dir "$m" || fail "cannot empty $m"; say "ok $nm is empty" ;;
        esac
    done
    sync; IN_LIST=""
    say "done wiped: $*"
}
# Factory reset, and advanced wipe's "data", as TWRP: Android's data goes, /data/media (the user's files) stays. Those files
# are encrypted with a key Android keeps in /data, so what leads to that key stays too, and with it the screen lock:
#   unencrypted, misc/vold            the wrapped keys (the system's, each user's)
#   system/locksettings.db, system_de/0/spblob, misc/keystore, misc/gatekeeper     what opens the user's own
WIPE_KEEP="media unencrypted lost+found misc/vold misc/keystore misc/gatekeeper system_de/0/spblob system/storage.xml
system/locksettings.db system/locksettings.db-journal system/locksettings.db-wal system/locksettings.db-shm"
prune() {   # root, folder below it ("" = root itself): all but WIPE_KEEP and the folders on the way to it
    for x_ in "$1/$2"* "$1/$2".[!.]* "$1/$2"..?*; do
        [ -e "$x_" ] || [ -L "$x_" ] || continue
        rel=${x_#"$1/"}; act=rm
        for k_ in $WIPE_KEEP; do
            case "$k_" in "$rel") act=keep; break ;; "$rel"/*) act=into ;; esac
        done
        case $act in
        rm) rm -rf "$x_" || echo "not removed: $x_" >> $LOG ;;
        into) if [ -d "$x_" ] && [ ! -L "$x_" ]; then ( prune "$1" "$rel/" ); else rm -f "$x_"; fi ;;
        esac
    done
}
sys_on_data() {   # the system that lives in userdata itself (a Linux put there): it is not Android's data then
    for _it in $ITEMS/*/item; do
        [ -f "$_it" ] && sed -n 's/^uses=//p' $_it | tr ',' '\n' | grep -qx "userdata:sys" && { sed -n 's/^name=//p' $_it; return; }
    done
}
op_wipe_android() {   # root: /data, or where another Android's data is open
    r_=${1:-/data}; lk_=/tmp/rb-data-locked; case $r_ in /mnt/rbos/*) lk_=$lk_.${r_##*/} ;; esac
    say "title Wipe Android's data"
    [ -n "$1" ] || { so_=$(sys_on_data); [ -z "$so_" ] || fail "$so_ lives in userdata, it is not Android's data. To remove it: Systems, delete. Nothing was wiped"; }
    [ -n "$1" ] || grep -q " /data " /proc/mounts || fail "/data is not open: unlock it first (Storage), or wipe internal storage too"
    if [ -d $r_/unencrypted ]; then   # encrypted files: only when everything that leads to their key is really there
        grep -q "system's file key" $lk_ 2>/dev/null && fail "Android's own folders could not be opened: only wiping internal storage too works"
        for k_ in unencrypted/key misc/vold/user_keys/ce/0 misc/vold/user_keys/de/0 misc/keystore/persistent.sqlite system/locksettings.db system_de/0/spblob; do
            [ -e $r_/$k_ ] || fail "$k_ is missing: your files could not be opened afterwards. Nothing was wiped"
        done
        for u_ in $r_/misc/vold/user_keys/ce/*; do
            [ "${u_##*/}" = 0 ] || fail "Android has another user or a work profile (${u_##*/}), whose files cannot be kept. Nothing was wiped"
        done
    fi
    say "step Removing apps, accounts and settings"
    prune $r_ ""
    sync
    [ -d $r_/media ] && [ ! -d $r_/app ] || fail "not everything could be removed (see the log)"
    say "ok your files and the screen lock are kept"
    say "done Android starts with its setup; internal storage is as it was"
}
op_factory_reset() {   # [data partition of an Android with partitions of its own]
    if [ -z "$1" ] || [ "$1" = userdata ]; then r0_="" n0_=Android; say "title Factory reset"
    else
        n0_=""
        for it in $ITEMS/*/item; do
            [ -f "$it" ] && grep -qx kind=android $it && sed -n 's/^uses=//p' $it | tr ',' '\n' | grep -qx "$1:data" && n0_=$(sed -n 's/^name=//p' $it)
        done
        say "title Factory reset of ${n0_:-$1}"
        [ -n "$n0_" ] || fail "$1 is not the data of an installed Android"
        r0_=/mnt/rbos/$1
        if ! grep -q " $r0_ " /proc/mounts && open_plain "$1"; then   # not encrypted: opened here
            l0_=$(other_androids | grep "^$1 "); l0_=${l0_#* }; m0_=${l0_#* }; osdata_note "$1" "${l0_%% *}" "${m0_%% *}" "$n0_"
        fi
        grep -q " $r0_ [^ ]* rw" /proc/mounts || fail "the data of $n0_ is not open, so your files could not be kept. Open it in Storage, or erase it all: Storage, partitions, $1, wipe. Nothing was wiped"
    fi
    IN_LIST=1; op_wipe_android $r0_; op_wipe_cache; IN_LIST=""
    say "done $n0_ starts with its setup; your files are kept"
}
op_wipe_data() {   # factory reset: userdata emptied, its metadata encryption key removed (a new one is made at boot)
    say "title Wipe internal storage"
    d=$(dev_of userdata) || fail "no userdata partition"
    guard $d
    meta_check   # before anything is erased
    unmount_dev $d
    say "step Formatting userdata"
    so_=$(sys_on_data)
    # the kind Android had there: a system may not be able to use the other one
    if [ -z "$so_" ] && [ "$(fs_of $d)" = ext4 ]; then mkfs_on $d ext4 || fail "mkfs failed"; say "ok ext4, as before"
    else mkfs_on $d f2fs-android || fail "mkfs failed"; say "ok f2fs (Android profile: encryption, quotas)"; fi
    [ -z "$so_" ] || say "ok $so_ was in it and is gone: delete its entry in Systems"
    say "step Removing its encryption key"; remove_meta_key; say "ok a new key is made at the next Android start"
    say "step Wiping cache"; wipe_cache_keep; say "ok cache (RobustBoot's folder kept)"
    say "step Mounting the new /data"
    mount_plain_data $(dev_of userdata) && say "ok /data is mounted, empty" || say "ok /data could not be mounted now (see the log)"
    say "done data wiped: Android starts with its setup"
}

