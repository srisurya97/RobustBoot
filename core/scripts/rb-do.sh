#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here, so any size over 2 GiB came out wrong
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# RobustBoot's actions: everything that writes. rb-ui runs one command at a time and shows its progress.
#   rb-do.sh flash   <image file> <partition>          write a raw image, then read it back and compare sha256
#   rb-do.sh format  <partition|/dev/block/X> <ext4|f2fs|vfat|exfat> [label]
#   rb-do.sh wipe    <cache|data>                     cache: format, keeping /cache/robustboot; data: factory reset
#   rb-do.sh backup  <folder> <partition>...           compressed images + SHA256SUMS, each read back and checked
#   rb-do.sh restore <folder> <partition>...           checks the files first, writes, reads back
#   rb-do.sh install <zip>                             runs the zip's own installer (update-binary), like TWRP
#   rb-do.sh install-sysimg <plan>                     Ubuntu Touch's signed archives into a boot item (pkg=<device-*.tar.xz>)
#   rb-do.sh delete-item <id> [free [keep]]            a boot item; free: its own partitions emptied, the ones made removed;
#                                                      keep: its data partition stays, its files open without it
#   rb-do.sh install-zip <plan>                        a zip into its own partitions (map=<its name> <partition> lines)
#   rb-do.sh can-write <partition|/dev/block/X>        only the write guard: says allowed or refused, writes nothing
#   rb-do.sh rb-install-boot                           RobustBoot into boot; what boot held becomes the first boot item
#   rb-do.sh rb-uninstall-boot [item]                  a boot item's image back into boot (default: the default item)
#                                                      RB_DROP_ITEMS=1: the saved boot items are deleted afterwards
#   rb-do.sh rb-install-recovery                       RobustBoot (running from boot) into the recovery partition too
#   rb-do.sh delete-snapshot <folder>                  a backup folder (one with SHA256SUMS, under RobustBoot-backup)
#   rb-do.sh mount|unmount|repair|grow|wipe-part <partition>
#                                                      grow: the filesystem fills its partition; wipe-part: a quick
#                                                      format with the filesystem it has (raw: zeros, small ones only)
#   rb-do.sh wipe dalvik                               the ART cache (/data/dalvik-cache, /cache/dalvik-cache)
#   rb-do.sh save-logs <folder> [rb] [kernel] [logcat] [pstore]
#   rb-do.sh module <folder> on|off|remove | modules-off <modules folder>   Magisk's own flag files
#   rb-do.sh delete-file <path>                        a file or folder on a storage (SD card, USB, internal)
# install reads: RB_ITEM_ID (the boot item it goes over), RB_KEEP_BOOT (1), RB_KEEP_RECOVERY (1), RB_WIPE_CACHE (0), RB_REBOOT (0), RB_ITEM_NAME (the system's
# name when it becomes a new boot item: the phone's own partitions, with no system there yet). install, install-item and
# install-zip read RB_EXTRA, RB_FORMAT, RB_WIPE_CACHE and RB_REBOOT too: queued zips (paths separated by |), run after the main one into the same partitions
# Partitions are named as in /dev/block/by-name (GPT names). Progress goes to /tmp/rb-op.status, one line each:
#   title <what>  |  step <what is being done>  |  ok <step done, details>  |  fail <why>  |  done <summary>
# Everything a tool prints goes to /tmp/rb-op.log.
#
# The write guard (rb-part-class.sh: the device's partitions.conf with the built-in Qualcomm rules,
# /rb/qcom-partitions.conf):
#   protected  never written, by any command
#   identity   written only by restore, from this phone's own backup (RB_IDENTITY_OK=1 set by restore itself)
#   unknown    on the phone's own disk but named by neither file: never written (TWRP's way: only what is listed)
#   other      writable (the lists' writable and keep names, and partitions RobustBoot made)
#   whole disks are never written here (partitioning has its own commands, which keep protected partitions in place)
B=/rb/bin
BB=$B/busybox
ST=/tmp/rb-op.status
LOG=/tmp/rb-op.log
. /system/bin/rb-kernel.sh
PCONF=/rb/partitions.conf
BYNAME=$(sed -n 's/^BYNAME=//p' /rb/device.env 2>/dev/null)
BYNAME=${BYNAME:-/dev/block/by-name}
export MKE2FS_CONFIG=/rb/etc/mke2fs.conf

# The log is shown live on the Operation screen: each step and result goes there too, with the time
say() {
    # one of several steps (wipe-list): its title and end are lines of the whole
    [ -z "$IN_LIST" ] || case "$*" in "title "*) set -- "step ${*#title }" ;; "done "*) set -- "ok ${*#done }" ;; esac
    _say="$*"; echo "$_say" >> $ST   # (a name of its own: variables are global here, and callers have an l)
    case ${_say%% *} in
    title) echo "[$(date +%T)] == ${_say#* }" ;;
    step) STEP=${_say#* }; echo "[$(date +%T)] -> $STEP" ;;
    ok) echo "[$(date +%T)]    ok ${_say#* }" ;;
    done) echo "[$(date +%T)] DONE ${_say#* }" ;;
    esac >> $LOG
}
fail() { echo "fail $*" >> $ST; echo "[$(date +%T)] FAIL $*" >> $LOG; exit 1; }
run() { echo "[$(date +%T)] + $*" >> $LOG; "$@" >> $LOG 2>&1; }
# dd that shows how far it is: the step gets "  45%" and the log a line, every 2 s. Measured by the bytes dd has
# read (/proc/<pid>/io rchar), against the size of if=.
# Cancel (rb-ui's button makes $CX): only while an operation says it can stop (can_cancel 1: backups, copies of files).
# Writing a partition never can: half an image is worse than the one before.
CX=/tmp/rb-op.cancel; CANCEL=0
can_cancel() { CANCEL=$1; echo "cancel $1" >> $ST; }
asked_to_stop() { [ "$CANCEL" = 1 ] && [ -e $CX ]; }
finish() {   # pid of a background step: waits for it, or ends it when asked to stop (then 130)
    while kill -0 $1 2>/dev/null; do
        asked_to_stop && { kill $1 2>/dev/null; wait $1 2>/dev/null; return 130; }
        sleep 0.3
    done
    wait $1
}
# The first bytes of a file or partition. (busybox's head -c reads a character at a time: 32 MB/s, dd at the eMMC's own speed)
first() { $BB dd if="$1" bs=1048576 count="$2" iflag=count_bytes,fullblock 2>/dev/null; }
# Their sha256. With the CPU's own instructions (core/rb-sha256) in one program; else through busybox's
sha256sum --first=0 /dev/null >/dev/null 2>&1 && SHA_ONE=1 || SHA_ONE=""
sha_first() { if [ -n "$SHA_ONE" ]; then sha256sum --first="$2" "$1"; else first "$1" "$2" | sha256sum; fi | cut -d' ' -f1; }
hash_of() {   # file or device [bytes]: its sha256 in $HASH, stoppable
    if [ -n "$2" ] && [ -n "$SHA_ONE" ]; then ( exec sha256sum --first="$2" "$1" ) > /tmp/rb-op.hash 2>/dev/null &
    elif [ -n "$2" ]; then first "$1" "$2" | sha256sum > /tmp/rb-op.hash &
    else ( exec sha256sum "$1" ) > /tmp/rb-op.hash 2>/dev/null & fi
    finish $!; _hr=$?; HASH=$(cut -d' ' -f1 /tmp/rb-op.hash 2>/dev/null); rm -f /tmp/rb-op.hash
    return $_hr
}
copy() {   # its variables are _c*: callers keep theirs (b, r, a ...)
    _csrc=""; for _ca in "$@"; do case $_ca in if=*) _csrc=${_ca#if=} ;; esac; done
    if [ -b "$_csrc" ]; then _ctotal=$(size_of "$_csrc"); else _ctotal=$(stat -c %s "$_csrc" 2>/dev/null); fi
    track "$_ctotal" dd "$@"
}
track() {   # bytes it will read, command...: runs it with its progress on the screen, stoppable (130)
    _ctotal=$1; shift
    echo "[$(date +%T)] + $*" >> $LOG
    "$@" >> $LOG 2>&1 &
    _cpid=$!; _cbase=$STEP; _clast=-1
    _ct=0
    while kill -0 $_cpid 2>/dev/null; do
        asked_to_stop && { kill $_cpid 2>/dev/null; wait $_cpid 2>/dev/null; return 130; }
        sleep 0.4; _ct=$(( (_ct + 1) % 5 )); [ $_ct = 0 ] || continue
        _cr=$(sed -n 's/^rchar: //p' /proc/$_cpid/io 2>/dev/null)
        [ -n "$_cr" ] && [ "${_ctotal:-0}" -gt 0 ] || continue
        _cpct=$((_cr * 100 / _ctotal)); [ $_cpct -gt 100 ] && _cpct=100
        [ $_cpct = $_clast ] && continue
        _clast=$_cpct
        if [ $_cpct -ge 100 ]; then echo "step $_cbase  (flushing to disk)" >> $ST
        else echo "step $_cbase  $_cpct%" >> $ST; fi
        echo "[$(date +%T)]    $((_cr / 1048576)) of $((_ctotal / 1048576)) MiB  ($_cpct%)" >> $LOG
    done
    wait $_cpid
}

# ---- partitions ----
# One name for a device everywhere here: /dev/block/<name>. On RobustBoot's own base that is a link to devtmpfs's
# /dev/<name> (rb-hotplug.sh), so a plain readlink -f gives a path no comparison with $dk or /dev/block/... matches:
# from 0.3.0 to 0.5.8 no partition of the phone's own disk could be made, made smaller or deleted
blk() { _bl=$($BB readlink -f "$1") && [ -n "$_bl" ] || return 1
        case $_bl in /dev/*) [ -e /dev/block/${_bl##*/} ] && _bl=/dev/block/${_bl##*/} ;; esac; echo "$_bl"; }
dev_of() {   # a by-name partition or a /dev/block path -> the block device
    case "$1" in /dev/*) d=$1 ;; *) d=$BYNAME/$1 ;; esac
    [ -e "$d" ] && { blk "$d"; return 0; }
    case "$1" in /dev/*|"") return 1 ;; esac
    # not in by-name (the internal disk's only): a partition of another disk (SD card, USB) by its GPT name; one only
    _dm=""
    for _du in /sys/class/block/*/uevent; do
        grep -qx "PARTNAME=$1" "$_du" 2>/dev/null || continue
        [ -z "$_dm" ] || return 1   # two disks have one by this name: which is meant is not known
        _dm=/dev/block/$(basename "$(dirname "$_du")")
    done
    [ -n "$_dm" ] && [ -b "$_dm" ] || return 1
    echo "$_dm"
}
name_of() {  # block device -> its GPT name (empty for a whole disk or an unnamed partition)
    _nn=$(sed -n 's/^PARTNAME=//p' /sys/class/block/$(basename "$1")/uevent 2>/dev/null)
    if [ -z "$_nn" ] && [ -e /sys/class/block/$(basename "$1")/partition ]; then
        # added without a restart (partx): the kernel has no name yet; the by-name link made with it has
        for _nl in $BYNAME/*; do
            [ "$(basename "$($BB readlink "$_nl")")" = "$(basename "$1")" ] && { _nn=$(basename "$_nl"); break; }
        done
    fi
    echo "$_nn"
}
class_of() { # GPT name -> protected / identity / unknown / other (rb-part-class.sh)
    [ -n "$1" ] || { echo other; return; }
    _c=$(sh /system/bin/rb-part-class.sh "$1" | cut -d' ' -f2)
    echo ${_c:-unknown}
}
guard() {    # may this command write this device?
    _gd=$1
    [ -e /sys/class/block/$(basename $_gd)/partition ] || fail "refused: $_gd is a whole disk"
    _gn=$(name_of $_gd)
    case $(class_of "$_gn") in
    protected) fail "refused: $_gn is protected (bootloader / TrustZone): RobustBoot never writes it" ;;
    identity) [ "$RB_IDENTITY_OK" = 1 ] || fail "refused: $_gn holds this phone's identity; only a restore of its own backup writes it"
              [ -n "$_why" ] && fail "refused: $_gn holds this phone's identity, and $_why" ;;
    unknown) fail "refused: $_gn is not in this phone's profile nor in RobustBoot's Qualcomm list, so nothing writes it (add it to partitions.conf once it is known to be safe)" ;;
    esac
    return 0
}
disk_of() {   # a partition -> its disk (mmcblk1), for the write speed shown while installing
    basename "$(dirname "$(readlink -f /sys/class/block/$(basename "$($BB readlink -f "$1")"))")"
}
size_of() { $B/busybox blockdev --getsize64 "$1"; }
fs_of() { $B/blkid -o value -s TYPE "$1" 2>/dev/null; }
# Where a device is mounted, the last mount first: by its number, because /proc/mounts has the path it was mounted by
# (/dev/block/by-name/cache, /dev/block/mmcblk0p25 and /dev/mmcblk0p25 are the same partition)
mounts_of() {
    _mn=$(cat /sys/class/block/$(basename "$($BB readlink -f "$1")")/dev 2>/dev/null); [ -n "$_mn" ] || return 0
    awk -v n="$_mn" '$3==n {print $5}' /proc/self/mountinfo | sort -r
}
unmount_dev() {   # unmount everything on this device (also through a dm device on top of it)
    for m in $(mounts_of "$1"); do run umount "$m" || run umount -l "$m"; done
    for h in /sys/class/block/$(basename $1)/holders/*; do
        [ -e "$h" ] || continue
        hd=/dev/block/$(basename $h)
        for m in $(mounts_of "$hd"); do run umount "$m" || run umount -l "$m"; done
        # the unlocked /data's mapping keeps the partition busy: gone with its mount
        hn=$(cat $h/dm/name 2>/dev/null); case $hn in rbdata*) run /rb/unlock/rb-dmkey unmap $hn ;; esac
    done
}
sha_of_dev() { sha_first "$1" "$2"; }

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
    say "title Flash $(basename "$f") to $p"
    [ -r "$f" ] || fail "cannot read $f"
    d=$(dev_of "$p") || fail "no partition $p"
    guard $d
    sparse=""; sz=$(stat -c %s "$f"); psz=$(size_of $d)
    if [ "$($B/busybox od -An -tx4 -N4 "$f" | tr -d ' ')" = "ed26ff3a" ]; then
        sparse=1; sz=$($B/rb-simg size "$f" 2>>$LOG) || fail "$(basename "$f") is a damaged sparse image"
    fi
    [ "$sz" -le "$psz" ] || fail "$(basename "$f") is $sz bytes${sparse:+ unpacked}, $p only $psz"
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
        say "done $p now holds $(basename "$f") (unpacked)"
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
    say "done $p now holds $(basename "$f")"
}
flash_rb_boot() {   # RobustBoot's own image over the RobustBoot in boot: with the marker that makes it the boot menu
    say "step Updating RobustBoot in boot"
    first "$1" $(img_bytes "$1") > /tmp/rb-self.img && img_set_cmdline /tmp/rb-self.img "$(cat /rb/own-cmdline.txt) rb.slot=boot"
    write_verify /tmp/rb-self.img $2; rm -f /tmp/rb-self.img
    say "done RobustBoot in boot was updated from $(basename "$1")"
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
op_wipe_android() {   # root: /data (tests give another folder)
    r_=${1:-/data}
    say "title Wipe Android's data"
    [ -n "$1" ] || grep -q " /data " /proc/mounts || fail "/data is not open: unlock it first (Storage), or wipe internal storage too"
    if [ -d $r_/unencrypted ]; then   # encrypted files: only when everything that leads to their key is really there
        grep -q "system's file key" /tmp/rb-data-locked 2>/dev/null && fail "Android's own folders could not be opened: only wiping internal storage too works"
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
op_factory_reset() {
    say "title Factory reset"; IN_LIST=1; op_wipe_android; op_wipe_cache; IN_LIST=""
    say "done Android starts with its setup; your files are kept"
}
op_wipe_data() {   # factory reset: userdata emptied, its metadata encryption key removed (a new one is made at boot)
    say "title Wipe internal storage"
    d=$(dev_of userdata) || fail "no userdata partition"
    guard $d
    meta_check   # before anything is erased
    unmount_dev $d
    say "step Formatting userdata"
    mkfs_on $d f2fs-android || fail "mkfs failed"
    say "ok f2fs (Android profile: encryption, quotas)"
    say "step Removing its encryption key"; remove_meta_key; say "ok a new key is made at the next Android start"
    say "step Wiping cache"; wipe_cache_keep; say "ok cache (RobustBoot's folder kept)"
    say "step Mounting the new /data"
    mount_plain_data $(dev_of userdata) && say "ok /data is mounted, empty" || say "ok /data could not be mounted now (see the log)"
    say "done data wiped: Android starts with its setup"
}

backup_undo() {   # cancelled: what this backup wrote goes, finished partitions too: part of a backup must not pass for one
    CANCEL=0; say "step Removing the unfinished backup"
    for q in $made; do rm -f "$dir/$q.img.gz" "$dir/$q.img.gz".[0-9]*; bk_forget $q; done
    [ -s "$sums" ] || rm -f "$sums" "$dir/IMAGES" "$dir/LOCK"
    rmdir "$dir" 2>/dev/null; sync
    fail "${1:-Cancelled.} The unfinished backup was removed."
}
# A snapshot folder: <partition>.img.gz for each (gzip of the raw partition; past 4 GB it goes on in .img.gz.1, .2 ...),
#   SHA256SUMS   of the files, as sha256sum -c reads it
#   IMAGES       "<sha256> <bytes> <partition>" of the raw contents: what a restored partition must read as
# Snapshots up to 0.5.8 hold <partition>.img, uncompressed, and no IMAGES: they are restored the same.
bk_forget() {   # partition: its lines go from both lists
    for _bl in "$dir/SHA256SUMS" "$dir/IMAGES"; do
        [ -f "$_bl" ] || continue
        awk -v p="$1" '$2 != p ".img" && $2 != p ".img.gz" && index($2, p ".img.gz.") != 1 && $3 != p' "$_bl" > "$_bl.new"; mv "$_bl.new" "$_bl"
    done
}
bk_size() { [ "$1" -ge 1048576 ] && echo "$(($1 / 1048576)) MiB" || echo "$((($1 + 1023) / 1024)) KiB"; }
bk_still() {   # device: its mounted file system stops being written while it is read (bk_go undoes it)
    STILL=""
    _bh=""; for _bd in /sys/class/block/$(basename "$1")/holders/*; do [ -e "$_bd" ] && _bh="$_bh $(mounts_of /dev/block/${_bd##*/})"; done
    for _bm in $(mounts_of $1) $_bh; do
        case " $STILL " in *" $_bm "*) continue ;; esac
        awk -v m="$_bm" '$2 == m {print $4}' /proc/mounts | grep -q '^rw' || continue
        # /cache read-only: RobustBoot's own screens write settings there and must get an answer. Any other is frozen: that
        # works with files open too, and writers wait (found on a phone: /data stayed busy and changed under the copy)
        if [ "$_bm" = /cache ] && $BB mount -o remount,ro "$_bm" 2>>$LOG; then STILL="$STILL ro:$_bm"
        elif $BB timeout 30 $BB fsfreeze --freeze "$_bm" 2>>$LOG; then STILL="$STILL fz:$_bm"
        else bk_go; return 1; fi
    done
    echo 3 > /proc/sys/vm/drop_caches   # nor what the raw partition's own cache still has from before
}
bk_go() {   # also when rb-do ends early
    for _bm in $STILL; do case $_bm in
        ro:*) $BB mount -o remount,rw "${_bm#ro:}" 2>>$LOG ;;
        fz:*) $BB fsfreeze --unfreeze "${_bm#fz:}" 2>>$LOG ;; esac; done; STILL=""
}
op_backup() {
    dir=$1; shift
    case " $* " in *" oem "*) ;; *" userdata "*) dev_of oem >/dev/null && set -- oem "$@" ;; esac   # its encryption key (op_restore)
    say "title Back up $# partitions"
    mkdir -p "$dir" || fail "cannot make $dir"
    for p in "$@"; do
        d=$(dev_of "$p") || fail "no partition $p"
        case " $(mounts_of $d) " in *" $(df_mount "$dir") "*) rmdir "$dir" 2>/dev/null; fail "$p holds the backup itself: leave it out, or save to the SD card or a USB drive" ;; esac
    done
    sums=$dir/SHA256SUMS; made=""; STILL=""; all=0; packed=0
    can_cancel 1
    stopped() { bk_go; asked_to_stop && backup_undo; [ "$1" = 3 ] && backup_undo "The storage is full."; backup_undo "$2."; }
    for p in "$@"; do
        d=$(dev_of "$p"); sz=$(size_of $d)
        say "step $p"
        made="$made $p"; bk_forget $p
        bk_still $d || stopped 1 "$p is being written by something and cannot be held still"
        track $sz rb-pack c $d "$dir/$p.img.gz" || stopped $? "$p could not be saved (see the log)"
        say "step $p  (checking)"
        # read back from the storage, not from memory (rb-pack has flushed it; a plain sync would wait for what is frozen)
        echo 3 > /proc/sys/vm/drop_caches
        gz=0; for g in "$dir/$p.img.gz" "$dir/$p.img.gz".[0-9]*; do [ -f "$g" ] && gz=$((gz + $(stat -c %s "$g"))); done
        rb-pack d "$dir/$p.img.gz" - 2>>$LOG | sha256sum > /tmp/rb-op.raw &
        finish $! || stopped $? "cannot read $p back"
        h=$(cut -d' ' -f1 /tmp/rb-op.raw); rm -f /tmp/rb-op.raw
        hash_of $d $sz || stopped $? "read of $p failed"
        bk_go
        [ "$HASH" = "$h" ] || stopped 1 "$p reads back differently: the storage may be failing"
        for g in "$dir/$p.img.gz" "$dir/$p.img.gz".[0-9]*; do
            [ -f "$g" ] || continue
            hash_of "$g" || stopped $? "cannot read ${g##*/} back"
            echo "$HASH  ${g##*/}" >> "$sums"
        done
        echo "$h $sz $p" >> "$dir/IMAGES"
        all=$((all + sz)); packed=$((packed + gz))
        say "ok $p $(bk_size $sz), $(bk_size $gz) saved"
    done
    asked_to_stop && backup_undo
    can_cancel 0
    # the screen lock its Android has (rb-ui warns before a restore): the security chip keeps half of it and forgets it at a reset
    case " $* " in *" userdata "*) for g in /data/system_de/0/spblob/*.pwd; do
        [ -f "$g" ] || continue
        case $($BB od -An -tx1 -N4 "$g" | tr -d ' \n') in 00000001) echo pattern ;; 00000003) echo PIN ;; ffffffff) continue ;; *) echo password ;; esac > "$dir/LOCK"
        say "ok note: this Android has a $(cat "$dir/LOCK"): after a reset the security chip refuses it"
    done ;; esac
    sync
    say "done $# partitions, $(bk_size $all) in $(bk_size $packed): $dir"
}

restore_open() {   # what was open before is open again: /cache holds RobustBoot's own settings and boot menu
    [ -n "$rs_parts" ] || return 0
    case "$had" in *"/cache "*) grep -q " /cache " /proc/mounts || { cd_=$(dev_of cache) && run mount -t $(fs_of $cd_) $cd_ /cache; } ;; esac
    case "$had" in *"/data "*) grep -q " /data " /proc/mounts || { ud=$(dev_of userdata)
        if [ -n "$(fs_of $ud)" ]; then mount_plain_data $ud; else say "ok internal storage is locked again: open it in Storage"; fi; } ;; esac
    case " $rs_parts " in *" $(super_part) "*) super_unmap; run $RBLP map $(dev_of $(super_part)) ;; esac
    rs_parts=""
}
op_restore() {
    dir=$1; shift
    [ -f "$dir/SHA256SUMS" ] || fail "no SHA256SUMS in $dir"
    has() { grep -qE "  $1\.img(\.gz)?\$" "$dir/SHA256SUMS"; }
    if [ $# = 0 ]; then   # every ordinary partition in it (identity ones are restored only by name, from Advanced)
        set -- $(for f in $(awk '{print $2}' "$dir/SHA256SUMS"); do case $f in *.gz.[0-9]*) continue ;; esac
                 p=${f%.gz}; p=${p%.img}
                 [ "$(class_of $p)" = other ] && dev_of $p >/dev/null && echo $p; done)
        [ $# -gt 0 ] || fail "nothing to restore in $dir"
    fi
    _n=$#; case " $* " in *" oem "*) ;; *" userdata "*) has oem && has userdata && _n=$((_n + 1)) ;; esac   # its key, see below
    say "title Restore $_n partition$([ $_n = 1 ] || echo s)"
    say "step Checking the backup files"
    keep=""
    for p in "$@"; do has "$p" && keep="$keep $p" || say "ok $p is not in this backup: skipped"; done
    # userdata is encrypted with a key kept on /metadata's partition: one without the other can never be read again
    case " $keep " in *" oem "*) ;; *" userdata "*)
        if has oem; then keep=" oem$keep"; say "ok with userdata its encryption key (oem) comes along"
        elif dev_of oem >/dev/null; then say "ok note: this backup has no oem: if userdata was encrypted, its key is not in it"; fi ;; esac
    set -- $keep
    [ $# -gt 0 ] || fail "none of them is in this backup"
    # everything is checked before anything is written
    for p in "$@"; do
        d=$(dev_of "$p") || fail "no partition $p"
        for f in $(awk -v p="$p" '$2 == p ".img" || $2 == p ".img.gz" || index($2, p ".img.gz.") == 1 {print $2}' "$dir/SHA256SUMS"); do
            say "step Checking $f"
            want=$(awk -v f="$f" '$2==f {print $1}' "$dir/SHA256SUMS" | tail -1)
            [ "$(sha256sum "$dir/$f" 2>/dev/null | cut -d' ' -f1)" = "$want" ] || fail "$f does not match its sha256: nothing was written"
        done
        if [ -f "$dir/$p.img.gz" ]; then
            sz=$(awk -v p="$p" '$3 == p {print $2}' "$dir/IMAGES" 2>/dev/null | tail -1)
            [ -n "$sz" ] || fail "IMAGES in the backup does not name $p: nothing was written"
        else sz=$(stat -c %s "$dir/$p.img"); fi
        [ "$sz" -le "$(size_of $d)" ] || fail "$p was $(bk_size $sz) and the partition is $(bk_size $(size_of $d)) now: nothing was written"
        case " $(mounts_of $d) " in *" $(df_mount "$dir") "*) fail "$p holds the backup itself: copy it to the SD card first" ;; esac
    done
    say "ok all files match"
    had=$(awk '$2 == "/cache" || $2 == "/data" {printf "%s ", $2}' /proc/mounts)
    rs_parts="$*"   # (restore_open runs when rb-do ends too: after a write that failed)
    for p in "$@"; do
        d=$(dev_of "$p") || fail "no partition $p"
        RB_IDENTITY_OK=1 guard $d    # a restore of the phone's own backup may write identity partitions
        unmount_dev $d
        say "step $p"
        # identity partitions are read-only in the kernel (rb-part-class.sh --apply): lifted for this write only,
        # put back when rb-do ends
        [ "$(class_of $p)" = identity ] && $BB blockdev --setrw $d
        if [ -f "$dir/$p.img.gz" ]; then
            sz=$(awk -v p="$p" '$3 == p {print $2}' "$dir/IMAGES" | tail -1); want=$(awk -v p="$p" '$3 == p {print $1}' "$dir/IMAGES" | tail -1)
            gz=0; for g in "$dir/$p.img.gz" "$dir/$p.img.gz".[0-9]*; do [ -f "$g" ] && gz=$((gz + $(stat -c %s "$g"))); done
            track $gz rb-pack d "$dir/$p.img.gz" $d || fail "write of $p failed"
        else
            sz=$(stat -c %s "$dir/$p.img"); want=$(awk -v f="$p.img" '$2==f {print $1}' "$dir/SHA256SUMS")
            copy if="$dir/$p.img" of=$d bs=1048576 conv=fsync || fail "write of $p failed"
        fi
        echo 3 > /proc/sys/vm/drop_caches
        say "step $p  (checking)"
        [ "$(sha_of_dev $d $sz)" = "$want" ] || fail "$p reads back differently"
        say "ok $p written and read back"
    done
    restore_open
    say "done $# partitions restored"
}

# The phone's own logical partitions during an install, as in TWRP: mapped writable and used by nobody, so that a ROM's
# installer can remove them and make its own, and a GApps zip can mount and fill them. Afterwards they are mapped again from
# what the zip left, read-only. An unlocked /data (rbdata...) stays as it is.
# What an installer must not write, locked in the kernel while it runs: read-only for every program, whatever its scripts do
# (a LineageOS zip unmounted the stand-ins it was given and wrote the phone's own system partition, santoni 2026-12-22).
# Mounted ones are left out. unlock_parts: every partition as its class says again (also when rb-do ends).
lock_parts() {
    for n_ in "$@"; do
        d_=$(dev_of $n_) || continue
        grep -qE "^/dev/(block/)?$(basename $d_) " /proc/mounts && continue
        $BB blockdev --setro $d_ && [ "$($BB blockdev --getro $d_)" = 1 ] || fail "cannot protect $n_: nothing was installed"
    done
}
lock_others() {   # the partitions the system being installed gets: everything else that starts or belongs to a system is locked
    gets=" $* "; ot_=""
    for n_ in boot recovery $({ sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"'; cat $ITEMS/*/item 2>/dev/null | sed -n 's/^uses=//p'; } |
              tr ',' '\n' | awk -F: '$2 != "cache" && $2 != "fw" && $1 != "" && !s[$1]++ {print $1}'); do
        case "$gets" in *" $n_ "*) ;; *) ot_="$ot_ $n_" ;; esac
    done
    lock_parts $ot_
    say "ok protected:$ot_"
}
unlock_parts() { sh /system/bin/rb-part-class.sh --apply >> $LOG 2>&1; }
# Stand-ins ($w/by-name) in place of the phone's links, for every program: nothing a script can unmount
links_swap() {   # folder with the links as the installer shall see them
    : > /tmp/rb-links
    for l_ in $1/*; do
        n_=$(basename $l_); a_=$($BB readlink $BYNAME/$n_); b_=$($BB readlink $l_)
        [ "$($BB readlink -f $BYNAME/$n_)" = "$($BB readlink -f $l_)" ] && continue
        echo "$n_ ${a_:--}" >> /tmp/rb-links
        ln -sfn $b_ $BYNAME/$n_
    done
}
links_back() {
    [ -f /tmp/rb-links ] || return 0
    while read -r n_ a_; do [ "$a_" = - ] && rm -f $BYNAME/$n_ || ln -sfn $a_ $BYNAME/$n_; done < /tmp/rb-links
    rm -f /tmp/rb-links
}
super_part() { sed -n 's/^SUPER_METADATA_PART=//p' /rb/device.env | tr -d '"'; }
super_unmap() {
    # own names (su_): a caller's $n was once the partition to delete, and became the last one unmapped here
    for su_n in $($RBLP dm-list | awk '$1 !~ /^rbdata/ {print $1}'); do
        su_d=dm-$($RBLP dm-list | awk -v n="$su_n" '$1==n {sub(/.*:/, "", $2); print $2}')
        for su_m in $(mounts_of /dev/$su_d); do
            run umount "$su_m" || run umount -l "$su_m"
        done
        run $RBLP dm-remove $su_n || { sleep 1; run $RBLP dm-remove $su_n; } || say "ok note: $su_n stays mapped (in use)"
    done
}
# Unticked partitions inside super. The zip removes the whole layout and makes it anew, and writes them all: the ones to keep
# are copied aside before (where there is most room: the card, a drive, the internal storage) and put back after.
lp_keep() {   # names: the logical ones among RB_SKIP
    : > /tmp/rb-lpkeep; [ -n "$1" ] || return 0
    ln_=0; for n in $1; do ln_=$((ln_ + $(size_of /dev/block/mapper/$n))); done
    best=""; bf=0
    for m in $(awk '$1 ~ "^/dev/" && $4 ~ /^rw/ && ($2 ~ /^\/(sdcard1|usb_otg|data)$/ || $2 ~ /^\/mnt\/rb\//) {print $2}' /proc/mounts); do
        case " $RB_FORMAT" in *" userdata:"*) [ $m = /data ] && continue ;; esac   # about to be emptied
        fr=$(( $($BB df -kP $m | awk 'NR == 2 {print $4}') )); [ $fr -gt $bf ] && { bf=$fr; best=$m; }
    done
    [ $bf -gt $((ln_ / 1024 + 65536)) ] || fail "keeping $(echo $1) needs $((ln_ / 1048576)) MiB of room for a copy: an SD card or a USB drive with that much free"
    for n in $1; do
        o=$best/.rb-keep-$n.img; say "step Copying $n aside"
        copy if=/dev/block/mapper/$n of=$o bs=1048576 || { rm -f $o; fail "cannot copy $n (see the log)"; }
        [ "$(sha256sum < $o | cut -c1-64)" = "$(sha256sum < /dev/block/mapper/$n | cut -c1-64)" ] || { rm -f $o; fail "the copy of $n differs"; }
        echo "$n $o" >> /tmp/rb-lpkeep; say "ok $n, checked"
    done
}
lp_back() {   # super is mapped again: what was kept goes over what the zip wrote. A smaller partition cannot take it
    [ -s /tmp/rb-lpkeep ] || return 0
    # mapped to write: mainline does not make a read-only mapping writable afterwards (blockdev --setrw)
    super_unmap; run $RBLP map $(dev_of $(super_part)) "" rw
    while read -r n o; do
        d=$(readlink -f /dev/block/mapper/$n); s=$(stat -c %s $o)
        if [ ! -b "$d" ]; then say "ok note: there is no $n now; the old one stays in $o"; continue; fi
        if [ "$(size_of $d)" -lt $s ]; then say "ok note: the new $n is smaller than the old one: the zip's stays"
        else
            say "step Putting the old $n back"; $BB blockdev --setrw $d 2>/dev/null
            write_verify $o $d; say "ok $n is the one from before"
        fi
        rm -f $o
    done < /tmp/rb-lpkeep
    rm -f /tmp/rb-lpkeep
    super_unmap; run $RBLP map $(dev_of $(super_part)) || say "ok note: the system partitions could not be mapped again"
}
super_open() {
    sm=$(super_part); [ -n "$sm" ] && sd_=$(dev_of $sm) || return 0
    say "step Letting go of the system partitions"
    super_unmap; : > /tmp/rb-super-open
    run $RBLP map $sd_ "" rw || say "ok note: $sm holds no layout yet: the zip has to make it"
    say "ok they are free for the installer"
}
super_back() {
    [ -f /tmp/rb-super-open ] || return 0
    rm -f /tmp/rb-super-open; super_unmap; run $RBLP map $(dev_of $(super_part)) || say "ok note: the system partitions could not be mapped again"
}
boot_back() {   # RobustBoot in boot again after an installer had the system's image there (also when rb-do ends early)
    [ -f /tmp/rb-lent ] && [ -s /tmp/rb-keep-boot.img ] || return 0
    rm -f /tmp/rb-lent; b=$(dev_of boot)
    say "step Putting RobustBoot back in boot"
    write_verify /tmp/rb-keep-boot.img $b
    say "ok RobustBoot is in boot again, read back and compared"
    rm -f /tmp/rb-keep-boot.img
}
op_sideload() {   # the zip on the computer, as a file (core/rb-sideload), with what the Sideload screen was set to
    RB_WIPE_CACHE=$(sed -n 's/^wipe=//p' /tmp/rb-sideload.on 2>/dev/null); rm -f /tmp/rb-sideload.on   # once
    TITLE="Sideload"; op_install "$1"
}
zx() {   # zip, file in it: to stdout. busybox first; bsdtar for zip64 (4 GB and more), which busybox cannot read
    if $BB unzip -l "$1" 2>/dev/null | grep -qF " $2" && $BB unzip -p "$1" "$2" 2>/dev/null > /tmp/rb-zx.$$ && [ -s /tmp/rb-zx.$$ ]; then cat /tmp/rb-zx.$$
    else $B/bsdtar -xOf "$1" "$2" 2>>$LOG; fi
    rm -f /tmp/rb-zx.$$
}
boot_ours() {   # an install that failed after its zip wrote boot, with no item yet to give that image to: RobustBoot back
    [ ! -f /tmp/rb-lent ] && [ -s /tmp/rb-keep-boot.img ] && ! is_rb_boot $(dev_of boot) || return 0
    say "step Putting RobustBoot back in boot"; write_verify /tmp/rb-keep-boot.img $(dev_of boot); say "ok read back and compared"
}
item_id_of() {   # a name -> its id: lower case, other characters one -, 20 at most (rb-ui: install_phone_go)
    echo "$1" | tr 'A-Z' 'a-z' | sed 's/[^a-z0-9]\{1,\}/-/g; s/^-//' | cut -c1-20 | sed 's/-$//'
}
item_target() {
    if [ -n "$RB_ITEM_ID" ]; then echo "$RB_ITEM_ID"
    elif [ -n "$RB_ITEM_NAME" ]; then item_id_of "$RB_ITEM_NAME"
    else get_setting boot_default; fi
}
# What RobustBoot runs on, for an installer's umount: LineageOS's backuptool.sh, on a phone whose super is empty, looks for
# "the mounts of <nothing>" and unmounts every one: /proc, /config (USB), /cache... (santoni, 2026-12-23). Found first on
# the installer's PATH; asked for one of these, it says no; anything else goes to the real one.
KEPT_MOUNTS="/ /proc /sys /dev /tmp /config /cache"
# Which ROM an item holds, from its zip's own metadata: the product's name (lineage_<device>, infinity_<device>...) and
# the Android level. Install tells an update from another ROM, or an older Android, by them.
item_rom_set() {   # id zip
    _if=$ITEMS/$1/item; [ -f "$_if" ] || return 0
    zx "$2" META-INF/com/android/metadata 2>/dev/null | tr -d '\r' > /tmp/rb-zm.$$
    _rm=$(sed -n 's#^post-build=[^/]*/\([^/]*\)/.*#\1#p' /tmp/rb-zm.$$ | head -1); _sd=$(sed -n 's/^post-sdk-level=\([0-9]*\).*/\1/p' /tmp/rb-zm.$$ | head -1)
    rm -f /tmp/rb-zm.$$
    { grep -vE '^(rom|sdk)=' "$_if" | if [ -n "$RB_ITEM_ID" ] && [ -n "$RB_ITEM_NAME" ]; then sed "s/^name=.*/name=$(echo "$RB_ITEM_NAME" | tr -cd 'A-Za-z0-9 ._-' | cut -c1-40)/"; else cat; fi
      [ -n "$_rm" ] && echo "rom=$_rm"; [ -n "$_sd" ] && echo "sdk=$_sd"; true; } > "$_if.new" && mv "$_if.new" "$_if" && sync
}
umount_guard() {   # folder: a umount in it
    mkdir -p $1
    { echo "#!$BB sh"
      echo "KEEP=\"$KEPT_MOUNTS\"; BB=$BB; ZIP=\"$(df_mount "$z")\""
      cat <<'GUARD'
o=""; p=""; no=0; skip=""
kept() {
    for k in $KEEP $ZIP; do [ "$1" = "$k" ] && return 0; done
    case $1 in /proc/*|/sys/*|/dev/*|/config/*|/rb/*) return 0 ;; esac; return 1
}
for a in "$@"; do
    [ -n "$skip" ] && { o="$o $a"; skip=""; continue; }
    case $a in
    -a) p="$p $($BB awk '{print $2}' /proc/mounts)" ;;
    -t|-O) o="$o $a"; skip=1 ;;
    -*) o="$o $a" ;;
    "") no=1 ;;
    *) p="$p $a" ;;
    esac
done
q=""
for a in $p; do
    m=$a; [ -b "$a" ] && { m=$($BB awk -v d="$($BB readlink -f "$a")" '$1 == d {print $2; exit}' /proc/mounts); m=${m:-$a}; }
    if kept "$($BB readlink -f "$m" || echo "$m")"; then no=1; echo "umount: $a stays (RobustBoot runs on it)" >&2; else q="$q $a"; fi
done
[ -n "$q" ] || exit $no
$BB umount $o $q || no=1
exit $no
GUARD
    } > $1/umount; chmod 755 $1/umount
    # The other commands here as well: a ROM's script (backuptool.sh, for GApps' addon.d) mounts its /system over ours, and
    # the ones in /system/bin are gone while it runs
    for _a in $($BB --list); do [ -e $1/$_a ] || ln -s $BB $1/$_a; done
}
df_mount() { $BB df -P "$1" 2>/dev/null | awk 'NR == 2 {print $6}'; }   # the storage a file is on
mounts_keep() { cat /proc/mounts > $w/mounts.before; }
mounts_restore() {   # an installer with its own umount took some away all the same: back, before anything else is read
    [ -r /proc/mounts ] || $BB mount -t proc proc /proc
    while read -r d_ m_ t_ _; do
        case $m_ in /proc|/sys|/config|/dev/pts|/sys/fs/pstore|/cache|"$(df_mount0 "$z")") ;; *) continue ;; esac
        awk -v m="$m_" '$2 == m {f = 1} END {exit !f}' /proc/mounts && continue
        $BB mount -t $t_ $d_ $m_ && say "ok $m_ was unmounted by the installer: mounted again"
    done < $w/mounts.before
}
df_mount0() { awk -v f="$1" 'index(f, $2 "/") == 1 && length($2) > l {l = length($2); m = $2} END {print m}' $w/mounts.before; }
# An installer reads a piece, unpacks it, writes it, reads the next: the card waits while the eMMC works and the other way
# round. So the zip is read into free memory ahead of it (the page cache: given up by itself when memory is needed).
zip_ahead() {
    ahead=""; [ -z "$TITLE" ] || return 0   # sideload: the zip comes from the computer piece by piece
    [ $(( $(stat -c %s "$1") / 1024 + 600000 )) -lt $(awk '/^MemAvailable/ {print $2}' /proc/meminfo) ] || return 0
    # its end first: on FAT that reads the file's whole chain. The installer starts there, and waited 55 s for those few
    # blocks behind the reading ahead (2026-12-24)
    tail -c 65536 "$1" > /dev/null
    $BB dd if="$1" of=/dev/null bs=1048576 2>/dev/null &
    ahead=$!
}
op_install() {   # the zip's installer, run as TWRP runs it: update-binary <api 3> <fd for its messages> <zip>
    z=$1
    say "title ${TITLE:-Install $(basename "$z")}"
    [ -r "$z" ] || fail "cannot read $z"
    w=/tmp/rb-install; rm -rf $w; mkdir -p $w
    say "step Reading the installer"
    zx "$z" META-INF/com/google/android/update-binary > $w/update-binary
    [ -s $w/update-binary ] || ! $BB unzip -l "$z" 2>/dev/null | grep -q ' payload\.bin$' ||
        fail "this ROM is made for phones with A/B slots (payload.bin); this phone has none. Look for the A-only version of it"
    [ -s $w/update-binary ] || fail "not an installer zip (no update-binary)"
    chmod 755 $w/update-binary
    say "ok update-binary, $(( $(stat -c %s $w/update-binary) / 1024 )) KiB"
    b=$(dev_of boot); rm -f /tmp/rb-keep-boot.img /tmp/rb-keep-recovery.img
    [ "${RB_KEEP_BOOT:-1}" = 1 ] && is_rb_boot $b && first $b $(img_bytes $b) > /tmp/rb-keep-boot.img
    # recovery holding RobustBoot (it is not in boot yet) is put back if the zip writes recovery
    r=$(dev_of recovery) && [ "${RB_KEEP_RECOVERY:-1}" = 1 ] && [ "$(img_cmdline $r)" = "$(cat /rb/own-cmdline.txt)" ] &&
        first $r $(img_bytes $r) > /tmp/rb-keep-recovery.img
    # RobustBoot is in boot. Kernel zips (AnyKernel) and Magisk patch the image they find in boot: that must be the
    # system's, not RobustBoot. So boot holds the system's own image while the installer runs (boot_back undoes it,
    # whatever happens; a power cut leaves the system starting directly, and RobustBoot in recovery).
    # Whose image that is: the item being installed over (RB_ITEM_ID), or a new system's on the phone's own partitions
    # (RB_ITEM_NAME: it has none yet, and another system's must not become it); a zip alone: the default system's
    rm -f /tmp/rb-lent; tid=$(item_target)
    id=$tid
    if [ -f /tmp/rb-keep-boot.img ] && [ -n "$id" ] && [ -s $ITEMS/$id/boot.img ]; then
        say "step Putting $(sed -n 's/^name=//p' $ITEMS/$id/item)'s boot image in place for the installer"
        echo "$id" > /tmp/rb-lent
        write_verify $ITEMS/$id/boot.img $b
        say "ok boot holds it while the installer runs"
    fi
    pre_format
    say "step Running it"
    say "watch $(disk_of $BYNAME/boot)"
    f=""; lps=""; rest=""
    for n in $RB_SKIP; do [ -e /dev/block/mapper/$n ] && [ ! -e $BYNAME/$n -o $n = system ] && lps="$lps $n" || rest="$rest $n"; done
    lp_keep "${lps# }"; RB_SKIP=${rest# }
    if [ -n "$RB_SKIP" ]; then   # unticked partitions: the installer sees /dev/null under their names
        fake_byname
        for n in $RB_SKIP; do ln -sf /dev/null $f/$n; done
        lock_parts $RB_SKIP
        say "ok not written: $RB_SKIP"
    fi
    super_open
    # a sideload can be stopped: rb-sideload then stops handing out the zip. CANCEL stays 0: no write of ours is ever cut
    [ -z "$TITLE" ] || echo "cancel 2" >> $ST
    zip_ahead "$z"
    run_updater "$z" $f; r=$?
    [ -z "$ahead" ] || kill $ahead 2>/dev/null
    [ -z "$TITLE" ] || echo "cancel 0" >> $ST
    unlock_parts; super_back; lp_back
    [ $r = 0 ] || boot_ours
    [ $r != 0 ] && [ -n "$TITLE" ] && [ -e $CX ] && fail "Cancelled. The system may be half installed: install it again before starting it."
    [ $r = 0 ] || fail "the installer stopped with error $r (see the log)"
    run_extras "$f" || { boot_ours; fail "a queued zip stopped (see the log); the main one was installed"; }
    sync
    if [ -f /tmp/rb-lent ]; then
        id=$(cat /tmp/rb-lent); b=$(dev_of boot); nm=$(sed -n 's/^name=//p' $ITEMS/$id/item)
        [ "$($BB dd if=$b bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "the zip left no boot image in boot: $nm keeps the one it had"
        if [ "$(sha_of_dev $b $(img_bytes $b))" = "$(sha256sum $ITEMS/$id/boot.img | cut -d' ' -f1)" ]; then
            say "ok the zip did not change $nm's boot image"
        else say "step Keeping $nm's new boot image"; item_boot_set $b $id; fi
        boot_back
    elif [ -f /tmp/rb-keep-boot.img ]; then   # the zip wrote its boot image over RobustBoot: move it into the boot item
        b=$(dev_of boot)
        if ! is_rb_boot $b; then
            say "step Keeping RobustBoot in boot"
            id=$tid; d=$ITEMS/$id
            if [ -z "$id" ] || [ ! -f $d/item ]; then   # no system there yet: the phone's own partitions become one
                nm=${RB_ITEM_NAME:-Android}
                id=$(item_id_of "$nm"); id=${id:-os}
                d=$ITEMS/$id; mkdir -p $d
                { echo "name=$nm"; echo "kind=android"; echo "kernel="
                  echo "where=Internal eMMC (the phone's own partitions)"
                  echo "uses=$(sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"')"; echo "sha256="; } > $d/item
                set_setting boot_default $id
            fi
            mkdir -p $d && first $b $(img_bytes $b) > $d/boot.img || fail "cannot keep the new boot image"
            h=$(sha256sum $d/boot.img | cut -d' ' -f1)
            sed -i "s/^sha256=.*/sha256=$h/; s/^kernel=.*/kernel=$(kver_of $d/boot.img)/" $d/item
            write_verify /tmp/rb-keep-boot.img $b
            say "ok the zip's boot image is now $id's; RobustBoot stays in boot"
        fi
        rm -f /tmp/rb-keep-boot.img
    fi
    # (a ROM: GApps, Magisk and kernels bring no system of their own and change nothing here)
    [ -n "$id" ] && $BB unzip -l "$z" 2>/dev/null | grep -qE ' (dynamic_partitions_op_list|system\.(new\.dat|transfer\.list).*)$' && item_rom_set "$id" "$z"
    if [ -f /tmp/rb-keep-recovery.img ]; then   # the zip wrote its own recovery: RobustBoot goes back
        r=$(dev_of recovery)
        if [ "$(img_cmdline $r)" != "$(cat /rb/own-cmdline.txt)" ]; then
            say "step Keeping RobustBoot as recovery"
            write_verify /tmp/rb-keep-recovery.img $r
            say "ok the zip's recovery was replaced by RobustBoot again"
        fi
        rm -f /tmp/rb-keep-recovery.img
    fi
    install_finish "installed"
}
pre_format() {   # RB_FORMAT: name:fs ..., like TWRP's wipe before an install (chosen on the install screen)
    for spec in $RB_FORMAT; do
        fd=$(dev_of ${spec%%:*}) || fail "no partition ${spec%%:*}"; guard $fd
        say "step Formatting ${spec%%:*} (${spec#*:})"; unmount_dev $fd; fs_format $fd ${spec#*:}
        [ "${spec%%:*}" = userdata ] && remove_meta_key
        say "ok"
    done
}
install_finish() {   # message: the install screen's options afterwards (RB_WIPE_CACHE, RB_REBOOT), then done
    [ "$RB_WIPE_CACHE" = 1 ] && { say "step Wiping caches"; wipe_cache_keep; rm -rf /data/dalvik-cache 2>/dev/null; say "ok /cache and the ART cache"; }
    if [ "$RB_REBOOT" = 1 ]; then say "done $1: restarting in 3 s"; sync; sleep 3; setprop sys.powerctl reboot,; exit 0; fi
    say "done $1"
}

# The installer's messages (fd 3): ui_print lines become steps, progress / set_progress become "progress <percent>"
# (edify: progress <part of the bar> <seconds> starts a new part; set_progress <0..1> is how far into that part)
fake_byname() {   # $w/by-name: the phone's partition links, for the installer to see changed ones
    f=$w/by-name; mkdir -p $f
    for l in $BYNAME/*; do ln -s "$(readlink -f $l)" $f/$(basename $l); done
}
# After rb-writeback: everything really onto the storage, and nothing went wrong on the way (the installer was told "done"
# before it was). The kernel's log is asked too: a device closed in between has forgotten its error.
io_errors() { dmesg 2>/dev/null | grep -cE 'I/O error|EXT4-fs error|mmc[0-9]+: .*(error|timeout)'; }
flush_checked() {   # errors before
    say "step Writing the rest to the storage"
    sync; _fe=0
    for _d in /dev/block/mapper/* $(readlink -f $BYNAME/* | sort -u); do
        [ -b "$_d" ] && [ "$($BB blockdev --getro "$_d" 2>/dev/null)" = 0 ] || continue
        $BB dd if=/dev/null of="$_d" bs=512 conv=notrunc,fsync 2>/dev/null || { echo "flush: error on $_d" >> $LOG; _fe=1; }
    done
    [ "$(io_errors)" -gt "$1" ] && { dmesg | grep -E 'I/O error|EXT4-fs error|mmc[0-9]+: .*(error|timeout)' | tail -5 >> $LOG; _fe=1; }
    [ $_fe = 0 ] && say "ok all of it is written" || say "ok note: the storage reported an error (see the log)"
    return $_fe
}
run_updater() {   # zip [by-name dir]: update-binary as TWRP runs it; with a dir, in a namespace where by-name is it
    mkfifo $w/pipe; _ioe=$(io_errors)
    umount_guard $w/bin; mounts_keep
    updater_reader $w/pipe &
    reader=$!
    if [ -n "$2" ]; then
        for bd in /dev/block/bootdevice/by-name /dev/block/platform/*/by-name /dev/block/platform/*/*/by-name; do
            [ -d "$bd" ] && [ "$(readlink -f $bd)" != "$(readlink -f $BYNAME)" ] && fail "$bd is a folder of its own: the installer would see the real partitions"
        done
        links_swap $2; binds=true
        # Installers built before Android 8 read properties through /property_contexts (prefix and area, two fields):
        # made from this system's contexts, shown only inside the installer's namespace
        pc=""
        if [ ! -e /property_contexts ]; then
            cat /*property_contexts /system/etc/selinux/*property_contexts /vendor/etc/selinux/*property_contexts 2>/dev/null |
                awk '$1 !~ /^#/ && NF >= 2 {print $1, $2}' > $w/property_contexts
            [ -s $w/property_contexts ] && : > /property_contexts && pc=1 &&
                binds="$binds && $BB mount --bind $w/property_contexts /property_contexts"
        fi
        # Older installers (Android 7) crash reading /proc/mounts once it lists 32 mounts or more (santoni, base
        # LineageOS 14.1: SIGSEGV at unmount("/system")); TWRP has far fewer. In the installer's own namespace only,
        # what it never needs is detached: cgroups, apex, linkerconfig, pstore, binder, firmware, two /mnt tmpfs,
        # and /data (the phone's userdata: a zip that finds /data mounted would use it instead of its own).
        trim="/dev/blkio /dev/cg2_bpf /dev/cpuctl /acct /dev/cpuset /dev/memcg /dev/stune /apex /linkerconfig"
        trim="$trim /mnt/installer /mnt/androidwritable /config /sys/fs/pstore /dev/binderfs /firmware /data"
        untrim=""; for m in $trim; do untrim="$untrim $BB umount -l $m 2>/dev/null;"; done
        PATH=$w/bin:/system/bin:/rb/bin unshare -m sh -c "$BB mount --make-rprivate / && $binds && {$untrim true; } && cd $w && echo \"mounts in the installer's namespace: \$(grep -c '' /proc/mounts)\" && rb-writeback ./update-binary 3 3 '$1'" \
            3>$w/pipe >> $LOG 2>&1; _r=$?
        [ -n "$pc" ] && rm -f /property_contexts
        links_back
    else
        ( cd $w && PATH=$w/bin:$PATH rb-writeback ./update-binary 3 3 "$1" 3>$w/pipe >> $LOG 2>&1 ); _r=$?
        mounts_restore
    fi
    wait $reader
    rm -f $w/pipe
    flush_checked $_ioe || { [ $_r = 0 ] && _r=5; }
    return $_r
}
# The queue (TWRP's "Add more zips"): RB_EXTRA, zip paths separated by |, each run after the main one, in order, with
# the same partitions (by-name dir $1, empty for the phone's own). Returns the first error; the main zip's
# update-binary is put back after.
run_extras() {
    [ -n "$RB_EXTRA" ] || return 0
    cp $w/update-binary $w/update-binary.main
    echo "$RB_EXTRA" | tr '|' '\n' > $w/extras
    _e=0
    while IFS= read -r x; do
        [ -n "$x" ] || continue
        say "step Installing $(basename "$x") (queued)"
        [ -r "$x" ] || { say "fail cannot read $x"; _e=1; break; }
        zx "$x" META-INF/com/google/android/update-binary > $w/update-binary
        [ -s $w/update-binary ] || { say "fail $(basename "$x") is not an installer zip"; _e=1; break; }
        chmod 755 $w/update-binary
        run_updater "$x" $1; _e=$?
        [ $_e = 0 ] || { say "fail $(basename "$x") stopped with error $_e"; break; }
        say "ok $(basename "$x")"
    done < $w/extras
    mv $w/update-binary.main $w/update-binary
    return $_e
}
plan_parts() {   # plan: its new= partitions made (or there already from an earlier run), its use= ones formatted
    have=0 want=0
    for n in $(sed -n 's/^new=//p' $1 | awk '{print $1}'); do want=$((want + 1)); [ -e $BYNAME/$n ] && have=$((have + 1)); done
    if [ $want -gt 0 ] && { [ $have = 0 ] || grep -q '^delete=' $1; }; then part_apply $1
    elif [ $have != $want ]; then fail "$have of the plan's $want partitions exist: change the plan"
    elif [ $want -gt 0 ]; then say "ok partitions $(sed -n 's/^new=//p' $1 | awk '{printf "%s ", $1}')exist already (used as they are)"; fi
    for u in $(sed -n 's/^use=//p' $1 | awk '$3 != "keep" {print $1 ":" $3}'); do
        ud=$(dev_of ${u%%:*}) || fail "no partition ${u%%:*}"; guard $ud
        say "step Formatting ${u%%:*}"; unmount_dev $ud; fs_format $ud ${u#*:}; say "ok ${u#*:}"
    done
}
store_item() {   # id folder sha: the new boot item into place, its boot image checked
    mkdir -p $ITEMS; rm -rf "${ITEMS:?}/${1:?}.old"; [ -d $ITEMS/$1 ] && mv $ITEMS/$1 $ITEMS/$1.old
    cp -r $2 $ITEMS/$1 && [ "$(sha256sum $ITEMS/$1/boot.img | cut -d' ' -f1)" = "$3" ] || fail "cannot write the boot item"
    rm -rf "${ITEMS:?}/${1:?}.old"
}
updater_reader() {
    $BB awk -v st=$ST -v lg=$LOG '
        function pct(p) { p = int(cur * 100); if (p > 100) p = 100; if (p != last) { print "progress " p >> st; fflush(st); last = p } }
        { print "updater: " $0 >> lg; fflush(lg)
          a = $0; sub(/^ */, "", a); sub(/^[^ ]* ?/, "", a)
          if ($1 == "ui_print" && a ~ /[^ ]/) { print "ok " a >> st; fflush(st) }
          else if ($1 == "progress") { base += seg; seg = $2 + 0; cur = base; pct() }
          else if ($1 == "set_progress") { cur = base + seg * ($2 + 0); pct() } }' < "$1"
}

# ---- RobustBoot in the boot partition ----
ITEMS=/cache/robustboot/items
MADE=/cache/robustboot/made   # the partitions RobustBoot made, one name a line
SET=/cache/robustboot/settings.conf
u32() { $BB od -An -tu4 -j"$2" -N4 "$1" 2>/dev/null | tr -d ' \n'; }
img_bytes() {   # a header v0 boot image's real length (header + kernel + ramdisk + second, page aligned)
    ks=$(u32 $1 8); rs=$(u32 $1 16); ss=$(u32 $1 24); ps=$(u32 $1 36)
    echo $(( ps + (ks + ps - 1) / ps * ps + (rs + ps - 1) / ps * ps + (ss + ps - 1) / ps * ps ))
}
# The command line is in two header fields: cmdline (512 bytes at 64: the first 511 characters) and extra_cmdline
# (1024 bytes at 608: the rest). Both are read; but santoni's bootloader passes only the first, so RobustBoot's own
# is built short (make-recovery) and img_set_cmdline refuses anything longer than 511.
img_cmdline() { { $BB dd if=$1 bs=1 skip=64 count=512; $BB dd if=$1 bs=1 skip=608 count=1024; } 2>/dev/null | tr -d '\000'; }
img_set_cmdline() {   # file "command line": written over both fields, the rest of each zeroed
    [ ${#2} -le 511 ] || fail "command line ${#2} characters: the bootloader reads only 511"
    a=$(printf '%s' "$2" | $BB cut -c1-511); z=${2#"$a"}
    $BB dd if=/dev/zero of=$1 bs=1 seek=64 count=512 conv=notrunc 2>/dev/null
    $BB dd if=/dev/zero of=$1 bs=1 seek=608 count=1024 conv=notrunc 2>/dev/null
    printf '%s' "$a" | $BB dd of=$1 bs=1 seek=64 conv=notrunc 2>/dev/null
    [ -z "$z" ] || printf '%s' "$z" | $BB dd of=$1 bs=1 seek=608 conv=notrunc 2>/dev/null
    [ "$(img_cmdline $1)" = "$2" ] || fail "the command line did not go into the header"
}
img_set_opt() {   # file key value: key=value on the image's command line, replacing an earlier one
    _oc=$(img_cmdline $1)
    case " $_oc " in *" $2="*) _oc=$(echo "$_oc" | sed "s|$2=[^ ]*|$2=$3|") ;; *) _oc="$_oc $2=$3" ;; esac
    img_set_cmdline $1 "$_oc"
}
is_rb_boot() { img_cmdline $1 | grep -q "rb.slot=boot"; }
set_setting() {   # key value
    mkdir -p $(dirname $SET); grep -v "^$1=" $SET > $SET.new 2>/dev/null; echo "$1=$2" >> $SET.new; mv $SET.new $SET
}
get_setting() { sed -n "s/^$1=//p" $SET 2>/dev/null | tail -1; }
kver_of() { sh /system/bin/rb-model.sh --kver "$1" 2>/dev/null; }
need_cache() { grep -q " /cache " /proc/mounts || fail "/cache is not mounted: boot items are kept there"; }

# RobustBoot's own image: the recovery partition, when it holds RobustBoot (its command line is ours)
rb_self_image() {   # -> /tmp/rb-self.img, with rb.slot=boot added to its command line
    r=$(dev_of recovery) || fail "no recovery partition"
    [ "$(img_cmdline $r)" = "$(cat /rb/own-cmdline.txt)" ] || fail "the recovery partition does not hold this RobustBoot"
    n=$(img_bytes $r)
    first $r $n > /tmp/rb-self.img
    img_set_cmdline /tmp/rb-self.img "$(cat /rb/own-cmdline.txt) rb.slot=boot"
}
write_verify() {   # file device
    sz=$(stat -c %s "$1"); want=$(sha256sum "$1" | cut -d' ' -f1)
    copy if="$1" of=$2 bs=1048576 conv=fsync || fail "write failed"
    echo 3 > /proc/sys/vm/drop_caches
    [ "$(sha_of_dev $2 $sz)" = "$want" ] || fail "read back differs"
}
op_rb_install_boot() {
    say "title Install RobustBoot to boot"
    need_cache
    b=$(dev_of boot) || fail "no boot partition"
    guard $b
    is_rb_boot $b && fail "RobustBoot is already in boot"
    if [ "$($BB dd if=$b bs=8 count=1 2>/dev/null | tr -d '\000')" != "ANDROID!" ]; then   # wiped, or never held a system
        id=$(get_setting boot_default); os=$(sed -n 's/^name=//p' $ITEMS/$id/item 2>/dev/null)
        say "ok boot is empty: nothing to keep${os:+ ($os is in the menu already)}"
    else
    say "step Keeping what boot holds as a boot item"
    # an item with this very image is there already (RobustBoot was uninstalled from boot before): that one is used
    id=""; bn=$(img_bytes $b); h=$(sha_of_dev $b $bn)
    for i in $ITEMS/*/item; do
        [ -f "$i" ] && [ "$(stat -c %s ${i%item}boot.img 2>/dev/null)" = "$bn" ] &&
            [ "$(sha256sum ${i%item}boot.img | cut -d' ' -f1)" = "$h" ] && { id=$(basename ${i%/item}); break; }
    done
    if [ -n "$id" ]; then
        os=$(sed -n 's/^name=//p' $ITEMS/$id/item); set_setting boot_default $id; sync
        say "ok $os is kept already (the same image, sha256 ${h%${h#????????????}})"
    else
        os=$(get_setting os_name); os=${os:-Android}
        id=$(echo "$os" | tr 'A-Z' 'a-z' | sed 's/[^a-z0-9]\{1,\}/-/g; s/^-//; s/-$//' | cut -c1-20); id=${id:-os}
        d=$ITEMS/$id; mkdir -p $d
        first $b $(img_bytes $b) > $d/boot.img || fail "cannot copy boot"
        h=$(sha256sum $d/boot.img | cut -d' ' -f1)
        [ "$(sha_of_dev $b $(stat -c %s $d/boot.img))" = "$h" ] || fail "the copy differs from boot"
        { echo "name=$os"; echo "kind=android"; echo "kernel=$(kver_of $d/boot.img)"
          echo "where=Internal eMMC (its own partitions)"; echo "uses=$(sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"')"
          echo "sha256=$h"; } > $d/item
        set_setting boot_default $id
        sync
        say "ok $os kept: $(( $(stat -c %s $d/boot.img) / 1048576 )) MiB, sha256 ${h%${h#????????????}}"
    fi
    fi
    say "step Preparing RobustBoot's image"
    rb_self_image
    [ "$(stat -c %s /tmp/rb-self.img)" -le "$(size_of $b)" ] || fail "RobustBoot is bigger than boot: nothing written"
    say "ok from the recovery partition, marked for boot"
    say "step Writing boot"
    write_verify /tmp/rb-self.img $b
    say "ok written and read back"
    say "done RobustBoot is in boot: at power-up it ${os:+starts $os or }shows the menu"
}
hdr_id() { $BB dd if=$1 bs=4 skip=144 count=5 2>/dev/null | $BB od -An -tx1 | tr -d ' \n'; }   # see rb-model.sh
hdr_label() { l=$($BB dd if=$1 bs=16 skip=3 count=1 2>/dev/null | tr -d '\000'); echo "${l:-an older build}"; }
op_rb_update_boot() {   # boot holds an other RobustBoot than recovery: put recovery's in boot; the boot items stay
    say "title Update RobustBoot in boot"
    b=$(dev_of boot) || fail "no boot partition"; r=$(dev_of recovery) || fail "no recovery partition"
    guard $b
    is_rb_boot $b || fail "boot does not hold RobustBoot: use Install"
    [ "$(hdr_id $b)" = "$(hdr_id $r)" ] && fail "boot already holds the same RobustBoot as recovery"
    say "ok boot: $(hdr_label $b), recovery: $(hdr_label $r)"
    say "step Preparing RobustBoot's image"
    rb_self_image
    [ "$(stat -c %s /tmp/rb-self.img)" -le "$(size_of $b)" ] || fail "RobustBoot is bigger than boot: nothing written"
    say "ok from the recovery partition, marked for boot"
    say "step Writing boot"
    write_verify /tmp/rb-self.img $b
    say "ok written and read back"
    [ "$(hdr_id $b)" = "$(hdr_id $r)" ] || fail "boot and recovery still differ"
    say "done boot holds RobustBoot $(hdr_label $b) now, the same as recovery; the boot menu is unchanged"
}
op_rb_uninstall_boot() {
    say "title Uninstall RobustBoot from boot"
    need_cache
    b=$(dev_of boot) || fail "no boot partition"
    guard $b
    is_rb_boot $b || fail "boot does not hold RobustBoot"
    id=${1:-$(get_setting boot_default)}
    [ -f $ITEMS/$id/boot.img ] || fail "no boot item $id"
    say "step Checking ${id}'s image"
    want=$(sed -n 's/^sha256=//p' $ITEMS/$id/item)
    [ -z "$want" ] || [ "$(sha256sum $ITEMS/$id/boot.img | cut -d' ' -f1)" = "$want" ] || fail "its image does not match its sha256"
    say "ok intact"
    say "step Writing boot"
    write_verify $ITEMS/$id/boot.img $b
    say "ok written and read back"
    n=$(sed -n 's/^name=//p' $ITEMS/$id/item)
    [ "$RB_DROP_ITEMS" = 1 ] && { rm -rf $ITEMS; say "ok the saved boot items were deleted"; }
    say "done boot holds $n again; it starts directly"
}

op_rb_install_recovery() {
    say "title Install RobustBoot as recovery"
    b=$(dev_of boot) || fail "no boot partition"; r=$(dev_of recovery) || fail "no recovery partition"
    guard $r
    is_rb_boot $b || fail "boot does not hold RobustBoot"
    say "step Preparing the image"
    first $b $(img_bytes $b) > /tmp/rb-rec.img
    img_set_cmdline /tmp/rb-rec.img "$(cat /rb/own-cmdline.txt)"
    [ "$(img_bytes /tmp/rb-rec.img)" -le "$(size_of $r)" ] || fail "the image is bigger than recovery"
    say "ok RobustBoot from boot, without the boot marker"
    say "step Writing recovery"
    write_verify /tmp/rb-rec.img $r
    say "ok written and read back"
    say "done RobustBoot is the recovery too (Volume Up + Power)"
}

# ---- partitioning (multi-boot): shrink one partition and add new ones right after it ----
# Plan file (rb-ui writes it, one item per line):
#   disk=<mmcblk0|mmcblk1>
#   shrink=<name> <new bytes> <fs after: f2fs-android|f2fs|ext4|vfat|exfat|keep-none>
#   new=<name> <bytes> <fs: f2fs-android|f2fs|ext4|vfat|exfat|none> [role] [after=<partition>]
#                                     (in order, after the shrunk partition; after=: right after that one)
# The table is saved first (sgdisk --backup, /cache/robustboot/gpt/). Only the shrunk entry's end and the new entries
# change: every other entry is compared byte for byte before and after. The kernel is told without a restart.
# The shrunk partition is formatted (its old filesystem would claim the old size); userdata also loses its
# encryption key, as in a factory reset. All formats are quick (no discard).
SGD=$B/sgdisk
gpt_entries() {   # disk -> one line per table entry: "<index> <128 bytes in hex>"
    $BB dd if=$1 bs=512 skip=1 count=1 2>/dev/null > /tmp/rb-gpt.hdr
    [ "$($BB head -c 8 /tmp/rb-gpt.hdr)" = "EFI PART" ] || return 1
    lba=$($BB od -An -tu4 -j 72 -N 4 /tmp/rb-gpt.hdr | tr -d ' ')
    n=$($BB od -An -tu4 -j 80 -N 4 /tmp/rb-gpt.hdr | tr -d ' ')
    [ "${n:-0}" -gt 0 ] && [ "${lba:-0}" -gt 1 ] || return 1
    $BB dd if=$1 bs=512 skip=$lba count=$(( (n * 128 + 511) / 512 )) 2>/dev/null | $BB head -c $((n * 128)) |
        $BB hexdump -v -e '128/1 "%02x" "\n"' | $BB awk '{print NR, $0}'
}
fs_format() {   # device fs: none = only the first MiB zeroed (no stale filesystem is found there)
    case $2 in
    none) saved_drop $1; $BB dd if=/dev/zero of=$1 bs=1048576 count=1 conv=fsync 2>>$LOG || fail "cannot clear $1" ;;
    *) mkfs_on $1 $2 || fail "mkfs $2 failed on $1" ;;
    esac
}
# /metadata on this layout is a named partition (oem). One without a file system holds no key: nothing to remove. One
# that does not mount stops a wipe before it begins: data erased and its old key kept is a phone that does not start
meta_check() {
    _md=$(dev_of oem) && [ -n "$(fs_of $_md)" ] && ! grep -q " /metadata " /proc/mounts || return 0
    _mm=/tmp/rb-meta.$$; mkdir -p $_mm
    run mount -t $(fs_of $_md) -o ro $_md $_mm || { rmdir $_mm; fail "/metadata (oem) does not mount, and it holds the data's key: nothing was erased"; }
    run umount $_mm; rmdir $_mm
}
remove_meta_key() {   # /metadata's vold key folder (userdata's encryption key), as a factory reset does
    md=$(dev_of oem) && [ -n "$(fs_of $md)" ] || return 0
    mm=/tmp/rb-meta.$$; mkdir -p $mm
    # /metadata's partition is read-only in the kernel (identity, rb-part-class.sh): a factory reset deletes the old
    # key folder there, so it is writable for this step; rb-do puts the guard back when it ends
    $BB blockdev --setrw $md
    if grep -q " /metadata " /proc/mounts; then mm=/metadata; else run mount -t $(fs_of $md) $md $mm || fail "cannot mount /metadata"; fi
    run rm -rf $mm/vold/metadata_encryption $mm/vold/checkpoint
    [ "$mm" = /metadata ] || { run umount $mm; rmdir $mm; }
}
part_delete() {   # disk item name...: the item's own partitions out of the table, the space left unallocated.
    # Another item's partition is never removed. The table before is saved; afterwards every other entry is
    # compared byte for byte.
    disk=$1 _owner=$2; shift 2; dels="$*"; dk=/dev/block/$disk
    dnums=""
    for dn in $dels; do
        dd_=$(dev_of $dn) || fail "no partition $dn"
        case $dd_ in ${dk}p*|${dk}[0-9]*) ;; *) fail "$dn is not on $disk" ;; esac
        guard $dd_
        for it in $ITEMS/*/item; do   # another system's partition is never removed
            [ -f "$it" ] || continue
            iid=$(basename $(dirname $it)); [ "$iid" = "$_owner" ] && continue
            sed -n 's/^uses=//p' $it | tr ',' '\n' | grep -q "^$dn:" && fail "$dn is used by $(sed -n 's/^name=//p' $it) too: not removed"
        done
        unmount_dev $dd_; [ -z "$(mounts_of $dd_)" ] || fail "$dn is still mounted"
        dnums="$dnums $(cat /sys/class/block/$(basename $dd_)/partition)"
    done
    # A disk the phone starts from (it holds a protected partition: the eMMC) must keep its table without holes:
    # Qualcomm's boot stages (sbl1, the bootloader) stop reading the table at the first empty entry, so every
    # partition after it would vanish and the phone would not start (santoni, 2026-12-16). Only the last used
    # entries may go.
    boot_disk=0
    for pp in /sys/class/block/${disk}*/partition; do
        [ -e "$pp" ] || continue
        [ "$(class_of "$(name_of /dev/block/$(basename $(dirname $pp)))")" = protected ] && boot_disk=1
    done
    if [ $boot_disk = 1 ]; then
        for pp in /sys/class/block/${disk}*/partition; do
            [ -e "$pp" ] || continue
            pno=$(cat $pp); case " $dnums " in *" $pno "*) continue ;; esac
            for dn_ in $dnums; do
                [ "$pno" -gt "$dn_" ] && fail "the phone starts from $disk: removing entry $dn_ would leave a gap before $(name_of /dev/block/$(basename $(dirname $pp))) (entry $pno), and its boot stages stop reading the table at the first gap. Not removed: format it instead"
            done
        done
    fi
    dmax=$($SGD -p $dk | sed -n 's/.*holds up to \([0-9]*\) entries.*/\1/p')
    mkdir -p /cache/robustboot/gpt
    dsnap=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S)-before-delete.gpt
    run $SGD --backup=$dsnap $dk || fail "cannot save the table"
    gpt_entries $dk > /tmp/rb-gpt.before || fail "cannot read the table entries"
    dargs=""; for n in $dnums; do dargs="$dargs -d $n"; done
    run $SGD $dargs $dk || fail "sgdisk refused to remove them (the table is unchanged)"
    $SGD -v $dk | grep -q "No problems found" || fail "the table does not verify after removing (saved: $dsnap)"
    gpt_entries $dk > /tmp/rb-gpt.after || fail "cannot read the table (saved: $dsnap)"
    n=0
    while read -r i hex; do
        case " $dnums " in *" $i "*) continue ;; esac
        [ "$(sed -n "${i}p" /tmp/rb-gpt.after)" = "$i $hex" ] || fail "entry $i changed (saved table: $dsnap)"
        n=$((n + 1))
    done < /tmp/rb-gpt.before
    [ $n = $((dmax - $(echo $dnums | wc -w))) ] || fail "compared $n entries (saved table: $dsnap)"
    for dno in $dnums; do run $B/partx -d --nr $dno $dk; done
    for dn in $dels; do rm -f $BYNAME/$dn; [ -f $MADE ] && sed -i "/^$dn\$/d" $MADE; done
    say "ok removed:$(for dn in $dels; do printf ' %s' $dn; done); the other $n entries unchanged; saved $dsnap"
}
part_apply() {   # the plan's partition changes (without title / done: op_install_item uses it too)
    # Where the new partitions go: after the shrunk partition (shrink=), else in the largest unallocated region; fresh=1
    # first makes a new, empty table (only on a disk with no protected or identity partition: an SD card or USB).
    plan=$1
    [ -r "$plan" ] || fail "no plan $plan"
    disk=$(sed -n 's/^disk=//p' $plan); dk=/dev/block/$disk
    case $disk in mmcblk[0-9]|sd[a-z]) ;; loop[0-9]*) [ "$RB_TEST" = 1 ] || fail "unknown disk $disk" ;; *) fail "unknown disk $disk" ;; esac
    [ -b $dk ] || fail "no disk $dk"
    # the package being installed must not be on a partition this erases (a new table, a removed partition, a
    # shrunk one that is formatted): it would be gone halfway (and all the other files there with it)
    _er=""; [ "$(plan_get fresh $plan)" = 1 ] && _er="$dk"
    for _x in $(sed -n 's/^delete=//p' $plan); do _er="$_er $(dev_of $_x)"; done
    while read -r _x _b _f; do case $_f in keep|keep-none) ;; *) _er="$_er $(dev_of $_x)" ;; esac; done <<EOF
$(sed -n 's/^shrink=//p' $plan)
EOF
    sed -n 's/^zip=//p; s/^pkg=//p' $plan | while IFS= read -r _pf; do
        [ -e "$_pf" ] || continue
        _pd=$(blk "$($BB df -P "$_pf" 2>/dev/null | awk 'NR == 2 {print $1}')")
        for _e in $_er; do
            case "$_pd" in "$_e"|"$_e"p[0-9]*|"$_e"[0-9]*)
                echo "$(basename "$_pf") is on $(name_of $_pd || echo $_pd), which this would erase: move it to another storage first (Files)" > /tmp/rb-pkg.why ;;
            esac
        done
    done
    [ -s /tmp/rb-pkg.why ] && { _w=$(cat /tmp/rb-pkg.why); rm -f /tmp/rb-pkg.why; fail "$_w"; }
    al=2048   # 1 MiB
    fresh=$(plan_get fresh $plan)
    if [ "$fresh" = 1 ]; then
        for pp in /sys/class/block/${disk}*/partition; do
            [ -e "$pp" ] || continue
            pn=$(name_of /dev/block/$(basename $(dirname $pp)))
            [ "$(class_of "$pn")" = other ] || fail "$disk holds $pn: a new table is refused on this disk"
        done
        say "step New partition table on $disk"
        for pp in /sys/class/block/${disk}*/partition; do [ -e "$pp" ] && unmount_dev /dev/block/$(basename $(dirname $pp)); done
        mkdir -p /cache/robustboot/gpt
        $SGD -p $dk >/dev/null 2>&1 && run $SGD --backup=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S).gpt $dk
        run $SGD -Z $dk >/dev/null 2>&1
        run $SGD -o $dk || fail "cannot make a new table on $disk"
        run $B/partx -d $dk
        for l in $BYNAME/*; do   # names of the partitions that went with the old table
            case "$(readlink $l)" in */$disk[0-9]*|*/${disk}p[0-9]*) rm -f $l ;; esac
        done
        say "ok empty GPT on $disk ($(( $(size_of $dk) / 1048576 )) MiB)"
    fi
    # delete=<name>: a system's own partitions, removed first so new ones can be made in their place (replacing
    # that system). Written as its own table change, checked entry by entry; the table before is saved.
    dels=$(sed -n 's/^delete=//p' $plan)
    [ -n "$dels" ] && { say "step Removing the partitions it replaces"; part_delete $disk "$(plan_get item $plan)" $dels; }
    # shrink=<name> <bytes> <fs|keep>: partitions made smaller (up to 4); each frees the space after it.
    # new=<name> <bytes|rest> <fs> [role] [after=<partition>]: made in the space right after that partition (its
    # shrunk end, or its end and the unallocated space after it), packed in plan order. Without after=: after the
    # (one) shrunk partition, or in the disk's largest unallocated space.
    used=" $($SGD -p $dk | awk '$1 ~ /^[0-9]+$/ {printf "%s ", $1}')"
    max=$($SGD -p $dk | sed -n 's/.*holds up to \([0-9]*\) entries.*/\1/p')
    [ -n "$max" ] || fail "$disk has no GPT partition table (a new one: fresh=1)"
    last=$($SGD -p $dk | sed -n 's/.*last usable sector is \([0-9]*\).*/\1/p')
    starts=$($SGD -p $dk | awk '$1 ~ /^[0-9]+$/ {print $2}')
    nsh=0 snums=" "
    sed -n 's/^shrink=//p' $plan > /tmp/rb-shrinks
    while read -r sn sbytes sfs; do
        [ -n "$sbytes" ] && [ -n "$sfs" ] || fail "bad shrink line"
        sd=$(dev_of $sn) || fail "no partition $sn"
        case $sd in ${dk}p*|${dk}[0-9]*) ;; *) fail "$sn is not on $disk" ;; esac
        guard $sd
        sb=$(basename $sd); snum=$(cat /sys/class/block/$sb/partition)
        case "$snums" in *" $snum "*) fail "$sn is shrunk twice in the plan" ;; esac
        sstart=$(cat /sys/class/block/$sb/start); ssize=$(cat /sys/class/block/$sb/size)
        newsec=$(( sbytes / 512 / al * al ))
        [ $newsec -ge $al ] && [ $newsec -le $ssize ] || fail "$sn: new size must be 1 MiB to its current size"
        nsh=$((nsh + 1)); snums="$snums$snum "
        [ $nsh -le 4 ] || fail "more than 4 partitions shrunk in one plan"
        eval "SN$nsh=\$sn SD$nsh=\$sd SB$nsh=\$sb SNUM$nsh=\$snum SST$nsh=\$sstart SSZ$nsh=\$ssize SNEW$nsh=\$newsec SFS$nsh=\$sfs"
    done < /tmp/rb-shrinks
    # the room after partition $1: from its (new) end to the next partition's start, or the last usable sector
    room_after() {
        _d=$(dev_of $1) || fail "no partition $1 (after=)"
        case $_d in ${dk}p*|${dk}[0-9]*) ;; *) fail "$1 is not on $disk" ;; esac
        _b=$(basename $_d); _st=$(cat /sys/class/block/$_b/start); _sz=$(cat /sys/class/block/$_b/size)
        _j=1; while [ $_j -le $nsh ]; do eval "[ \"\$SN$_j\" = $1 ] && _sz=\$SNEW$_j"; _j=$((_j + 1)); done
        rpos=$((_st + _sz)); rlim=$last
        for _s in $starts; do [ $_s -gt $_st ] && [ $_s -le $rlim ] && rlim=$((_s - 1)); done
    }
    if [ $nsh -ge 1 ]; then room_after $SN1; dpos=$rpos; dlim=$rlim
    else
        dpos=$($SGD -f $dk | tail -1); dlim=$($SGD -E $dk | tail -1)
    fi
    args="" news="" rooms=" "; free=1
    while read -r ln; do
        case "$ln" in new=*) ;; *) continue ;; esac
        set -- ${ln#new=}; pnm=$1; bytes=$2; fs=$3; aft=""
        for _a in $4 $5; do case $_a in after=*) aft=${_a#after=} ;; esac; done
        [ -n "$fs" ] || fail "plan line without a filesystem: $ln"
        echo "$pnm" | grep -qE '^[A-Za-z0-9_]{1,35}$' || fail "bad partition name: $pnm"
        [ -e $BYNAME/$pnm ] && fail "a partition named $pnm exists already"
        [ "$(class_of $pnm)" = other ] || fail "$pnm is a reserved name"
        if [ -n "$aft" ]; then
            echo "$aft" | grep -qE '^[A-Za-z0-9_]{1,35}$' || fail "bad after=: $aft"
            case "$rooms" in *" $aft "*) eval "pos=\$RP_$aft limit=\$RL_$aft" ;;
                *) room_after $aft; pos=$rpos; limit=$rlim; rooms="$rooms$aft " ;; esac
        else
            [ -n "$dpos$dlim" ] || fail "no unallocated space on $disk"
            pos=$dpos; limit=$dlim
        fi
        case "$pos$limit" in *[!0-9]*|"") fail "no room for $pnm on $disk" ;; esac
        while case "$used" in *" $free "*) true ;; *) false ;; esac; do free=$((free + 1)); done
        [ $free -le $max ] || fail "the partition table has no free entry (it holds $max)"
        case $bytes in rest) sec=$(( (limit + 1 - (pos + al - 1) / al * al) / al * al )) ;;
                       *) sec=$(( (bytes / 512 + al - 1) / al * al )) ;; esac
        start=$(( (pos + al - 1) / al * al )); end=$((start + sec - 1))
        # a size planned to fill the room exactly can overrun it by the disk's own end (its backup table, 33 sectors)
        # and the alignment: under 4 MiB over, it is made that much smaller to fit
        if [ $end -gt $limit ] && [ $((end - limit)) -le 8192 ]; then
            sec=$(( (limit + 1 - start) / al * al )); end=$((start + sec - 1))
            say "ok $pnm made $(( sec / 2048 )) MiB, to fit the room"
        fi
        [ $sec -ge $al ] && [ $end -le $limit ] || fail "$pnm does not fit: needs up to sector $end, room up to $limit"
        args="$args -n $free:$start:$end -t $free:8300 -c $free:$pnm"
        news="$news $free:$pnm:$fs"; used="$used$free "
        if [ -n "$aft" ]; then eval "RP_$aft=$((end + 1)) RL_$aft=$limit"; else dpos=$((end + 1)); fi
    done < $plan
    [ -n "$news" ] || [ $nsh -gt 0 ] || fail "the plan changes no partition"
    shr=""; j=1; while [ $j -le $nsh ]; do eval "shr=\"\$shr\$SN$j: \$((SSZ$j / 2048)) MiB -> \$((SNEW$j / 2048)) MiB; \""; j=$((j + 1)); done
    say "ok ${shr}new:$(for x in $news; do printf ' %s' "${x#*:}"; done | sed 's/:[a-z0-9-]*//g')"

    say "step Saving the partition table"
    mkdir -p /cache/robustboot/gpt
    snap=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S).gpt
    run $SGD --backup=$snap $dk || fail "cannot save the table"
    gpt_entries $dk > /tmp/rb-gpt.before || fail "cannot read the partition table entries"
    [ "$(wc -l < /tmp/rb-gpt.before)" = "$max" ] || fail "read $(wc -l < /tmp/rb-gpt.before) table entries, the table holds $max"
    say "ok $snap"

    # each shrunk one: unmounted, and its filesystem made smaller first when its files are kept (all of them before
    # the table changes: a filesystem smaller than its partition is harmless if a later one fails)
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j sd=\$SD$j newsec=\$SNEW$j sfs=\$SFS$j"
        say "step Unmounting $sn"
        unmount_dev $sd
        [ -z "$(mounts_of $sd)" ] || fail "$sn is still mounted"
        say "ok"
        if [ "$sfs" = keep ]; then   # files kept: the filesystem is made smaller first (ext4 only: resize2fs)
            say "step Shrinking $sn's filesystem (files kept)"
            case $(fs_of $sd) in
            ext4)
                run $B/e2fsck -f -y $sd; [ $? -le 1 ] || fail "$sn has errors e2fsck could not fix"
                run $B/resize2fs $sd $((newsec / 2))K || fail "$sn's files do not fit in $((newsec / 2048)) MiB (nothing changed)"
                run $B/e2fsck -f -n $sd || fail "$sn does not check clean after shrinking" ;;
            f2fs)   # the kernel moves the blocks (mounted); an encrypted one (metadata encryption) does not mount here
                run $B/fsck.f2fs -f $sd || fail "$sn has errors"
                # the kernel resizes f2fs to whole sections only (EINVAL otherwise): a section is segments-per-section
                # x 2 MiB (fsck reports it). The filesystem ends at or before the partition's new end.
                sps=$($B/fsck.f2fs $sd 2>&1 | sed -n 's/.*Segments per section = \([0-9]*\).*/\1/p' | head -1)
                secs=$(( ${sps:-1} * 4096 )); fsec=$((newsec / secs * secs))
                say "ok its filesystem: $((fsec / 2048)) MiB (whole $(( secs / 2048 )) MiB sections)"
                fm=/tmp/rb-f2fs.$$; mkdir -p $fm
                run mount -t f2fs $sd $fm || fail "$sn does not mount (encrypted?): its files cannot be kept"
                # the kernel's cleaner moves blocks out of the cut-off end; it may need more than one pass (EAGAIN)
                for t in 1 2 3 4 5; do sync; run $RBLP f2fs-shrink $fm $((fsec * 512)); r=$?; [ $r = 0 ] && break; done
                run $BB umount $fm; rmdir $fm
                [ $r = 0 ] || fail "the kernel could not move $sn's blocks below $((newsec / 2048)) MiB (nothing changed; a smaller cut may work)"
                run $B/fsck.f2fs -f $sd || fail "$sn does not check clean after shrinking" ;;
            *) fail "$sn is $(fs_of $sd): its files can only be kept on ext4 or f2fs" ;;
            esac
            say "ok $((newsec / 2048)) MiB, checked"
        fi
        j=$((j + 1))
    done

    say "step Writing the partition table"
    sargs=""
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j snum=\$SNUM$j sstart=\$SST$j newsec=\$SNEW$j"
        tc=$($SGD -i $snum $dk | sed -n 's/^Partition GUID code: \([^ ]*\).*/\1/p')
        ug=$($SGD -i $snum $dk | sed -n 's/^Partition unique GUID: \([^ ]*\).*/\1/p')
        at=$($SGD -i $snum $dk | sed -n 's/^Attribute flags: \([0-9a-fA-F]*\).*/\1/p')
        [ "$at" = 0000000000000000 ] || fail "$sn has attribute flags $at: not handled"
        sargs="$sargs -d $snum -n $snum:$sstart:$((sstart + newsec - 1)) -t $snum:$tc -u $snum:$ug -c $snum:$sn"
        j=$((j + 1))
    done
    run $SGD $sargs $args $dk || fail "sgdisk refused the change (the table is unchanged)"
    $SGD -v $dk >> $LOG 2>&1; $SGD -v $dk | grep -q "No problems found" || fail "the new table does not verify (saved table: $snap)"
    gpt_entries $dk > /tmp/rb-gpt.after || fail "cannot read the new table (saved table: $snap)"
    [ "$(wc -l < /tmp/rb-gpt.after)" = "$max" ] || fail "the new table has a different size (saved table: $snap)"
    keep="$snums$(for x in $news; do printf '%s ' ${x%%:*}; done)"
    nchg=$(echo $snums $news | wc -w)
    n=0
    while read -r i hex; do
        case "$keep" in *" $i "*) continue ;; esac
        [ "$(sed -n "${i}p" /tmp/rb-gpt.after)" = "$i $hex" ] || fail "entry $i changed (saved table: $snap)"
        n=$((n + 1))
    done < /tmp/rb-gpt.before
    [ $n = $((max - nchg)) ] || fail "compared $n entries, expected $((max - nchg))"
    say "ok verified; the other $n entries are unchanged byte for byte"

    say "step Telling the kernel"
    # partx tells the kernel one entry at a time (the disk is in use: it cannot re-read the whole table). If the
    # kernel re-read it by itself (a disk nothing uses), the entries are there already: start and size decide.
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j sb=\$SB$j snum=\$SNUM$j sstart=\$SST$j newsec=\$SNEW$j"
        [ "$(cat /sys/class/block/$sb/size)" = $newsec ] || run $B/partx -u --nr $snum $dk
        [ "$(cat /sys/class/block/$sb/size)" = $newsec ] || fail "the kernel still sees $sn's old size"
        [ "$(cat /sys/class/block/$sb/start)" = $sstart ] || fail "the kernel sees $sn at another start"
        j=$((j + 1))
    done
    case $disk in *[0-9]) pfx=${disk}p ;; *) pfx=$disk ;; esac
    for x in $news; do
        num=${x%%:*}; r=${x#*:}; pnm=${r%%:*}; pd=/dev/block/$pfx$num; pb=$pfx$num
        [ -e /sys/class/block/$pb ] || run $B/partx -a --nr $num $dk
        for i in 1 2 3 4 5 6 7 8 9 10; do [ -b $pd ] && break; sleep 0.5; done
        [ -b $pd ] || fail "no device $pd"
        want=$($SGD -i $num $dk | sed -n 's/^First sector: \([0-9]*\).*/\1/p') wsz=$($SGD -i $num $dk | sed -n 's/^Partition size: \([0-9]*\).*/\1/p')
        [ "$(cat /sys/class/block/$pb/start)" = "$want" ] && [ "$(cat /sys/class/block/$pb/size)" = "$wsz" ] ||
            fail "the kernel sees $pb at another place than the table"
        # added by partx, a partition has no name until the next start (the kernel's call carries none): the place
        # was checked against the table above; a different name would be another partition
        pn=$(name_of $pd); [ -z "$pn" ] || [ "$pn" = "$pnm" ] || fail "$pd is named $pn, not $pnm"
        [ -e $BYNAME/$pnm ] || ln -s $pd $BYNAME/$pnm
        echo $pnm >> $MADE   # made by RobustBoot: removed again when its system is deleted
    done
    say "ok without a restart"

    say "step Formatting"
    fdone=""
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j sd=\$SD$j sfs=\$SFS$j"
        case $sfs in keep|keep-none) ;; *) fs_format $sd $sfs; [ "$sn" = userdata ] && remove_meta_key ;; esac
        fdone="$fdone$sn ($sfs), "
        j=$((j + 1))
    done
    for x in $news; do num=${x%%:*}; r=${x#*:}; fs_format /dev/block/$pfx$num ${r#*:}; done
    say "ok $fdone$(for x in $news; do r=${x#*:}; printf '%s (%s) ' ${r%%:*} ${r#*:}; done)"
    PART_SNAP=$snap
}
op_partition() { say "title Partitions"; part_apply "$1"; say "done partitions made; the old table is saved in $PART_SNAP"; }
op_part_delete() {   # name: one partition out of the table, its space left unallocated (Partitions screen)
    # Not a critical or identity one, not one a system uses, and on a disk with the phone's own partitions (the
    # internal eMMC: the bootloader knows them by name) only one RobustBoot made.
    pn=$1; d=$(dev_of $pn) || fail "no partition $pn"
    say "title Delete partition $pn"; self_part "$pn" table
    [ "$pn" = cache ] && fail "cache holds RobustBoot's systems list and settings: it stays"
    [ "$(class_of $pn)" = other ] || fail "$pn is critical: the phone needs it"
    for it in $ITEMS/*/item; do
        [ -f "$it" ] && sed -n 's/^uses=//p' $it | tr ',' '\n' | grep -q "^$pn:" &&
            fail "$(sed -n 's/^name=//p' $it) uses $pn: delete that system instead"
    done
    grep -E "^keep[[:space:]]" $PCONF | tr ' \t' '\n\n' | grep -qx "$pn" && fail "$pn holds firmware the phone needs to run: it stays (it can be formatted or flashed)"
    disk=$(disk_of $d)
    say "step Removing $pn"
    part_delete $disk "" $pn
    say "done $pn is deleted; its space is unallocated"
}

# ---- install a zip as a new boot item, into its own partitions ----
# Plan file: as for partition (disk=, shrink=, new=... with a 4th field, the role: sys, data or meta), plus
#   zip=<path>   item=<id>   name=<display name>
# The new= lines may be left out when the partitions exist already (installing again into the same item).
# How: the zip's installer is run as written, but in a mount namespace of its own whose /dev/block/by-name points
# "system" at a window of the new super partition (a loop device), "cust" (the layout's second block device, if any)
# at a second window after it, and "boot" at a file. Afterwards the layout is made one block device (rb-lp flatten),
# so the new system needs nothing outside its own partition. Its fstab (boot ramdisk and vendor) is changed to use
# the item's data and metadata partitions; its command line names its super partition.
RBLP=${RBLP:-$B/rb-lp}
plan_get() { sed -n "s/^$1=//p" "$2" | head -1; }
# ext4 checked read-only. One finding is accepted: "Padding at end of inode bitmap is not set", left by Android's
# make_ext4fs in the system images of Android 7 and older (cosmetic: e2fsck would only set those bits). Any other
# finding fails.
ext4_check() {
    echo "+ $B/e2fsck -fn $1" >> $LOG
    _o=$($B/e2fsck -fn "$1" 2>&1); _c=$?
    echo "$_o" >> $LOG
    [ $_c = 0 ] && return 0
    [ $_c = 4 ] || return 1
    _f=$(echo "$_o" | grep -E "\? no\$" | grep -v "^Padding at end of inode bitmap is not set\. Fix\? no\$")
    [ -z "$_f" ] && echo "$_o" | grep -q "^Padding at end of inode bitmap is not set" || return 1
    say "ok $(basename "$1"): checked; only the inode bitmap's end padding is unset (made by Android's make_ext4fs: harmless)"
}
put32() { printf "$(printf '\\%03o\\%03o\\%03o\\%03o' $(($3 & 255)) $((($3 >> 8) & 255)) $((($3 >> 16) & 255)) $((($3 >> 24) & 255)))" |
    $BB dd of=$1 bs=1 seek=$2 conv=notrunc 2>/dev/null; }
fstab_dev() {   # fstab mountpoint -> the by-name partition mounted there ("" if none or not by name)
    awk -v m="$2" '$1 !~ /^#/ && $2 == m {print $1; exit}' "$1" | sed -n 's#^/dev/block/\(.*/\)\{0,1\}by-name/##p'
}
fstab_patch() {   # in out data meta: the partitions at /data and /metadata replaced by the item's, same length
    # (the name is space padded: fstab fields are whitespace separated), so files stored in place can be patched
    _fi=$1; _fo=$2; cp "$_fi" "$_fo"
    for _fm in /data:$3 /metadata:$4; do
        _fp=${_fm%%:*}; _fn=${_fm#*:}; _fd=$(fstab_dev "$_fi" $_fp)
        [ -n "$_fd" ] || { [ $_fp = /metadata ] && continue; fail "the fstab mounts no by-name partition at $_fp"; }
        [ ${#_fn} -le ${#_fd} ] || fail "$_fn is longer than $_fd: the name must fit in place"
        _fpad=$(printf "%-${#_fd}s" "$_fn")
        sed -i "s#^\(/dev/block/\([^ \t]*/\)\{0,1\}by-name/\)$_fd\([[:space:]]\)#\1$_fpad\3#" "$_fo"
    done
    [ "$(stat -c %s "$_fi")" = "$(stat -c %s "$_fo")" ] || fail "the patched fstab changed length"
    [ "$(fstab_dev "$_fo" /data)" = "$3" ] || fail "fstab: /data does not point at $3 after the patch"
}
ramdisk_of() {   # boot image (header v0), out: its ramdisk, decompressed (gzip, lz4 or none)
    _ri=$1
    [ "$($BB head -c 8 $_ri)" = "ANDROID!" ] && [ "$(u32 $_ri 40)" = 0 ] || fail "the boot image is not header v0: not handled"
    _rks=$(u32 $_ri 8); _rrs=$(u32 $_ri 16); _rps=$(u32 $_ri 36)
    $BB dd if=$_ri bs=$_rps skip=$((1 + (_rks + _rps - 1) / _rps)) count=$(( (_rrs + _rps - 1) / _rps )) 2>/dev/null |
        $BB dd bs=1048576 count=$_rrs iflag=count_bytes,fullblock 2>/dev/null > $2.c
    case "$($BB head -c 4 $2.c | $BB hexdump -v -e '4/1 "%02x"')" in
    1f8b*) $BB gunzip -c $2.c > $2 ;;
    02214c18|04224d18) $B/lz4 -dc $2.c > $2 2>/dev/null ;;
    303730*) cp $2.c $2 ;;
    *) fail "the ramdisk is in a format not handled" ;;
    esac
    rm -f $2.c
}
ramdisk_fstab() {   # boot image, dir: its first-stage fstab (fstab.<androidboot.hardware>) extracted there; prints the name
    _hw=$(img_cmdline $1 | tr ' ' '\n' | sed -n 's/^androidboot.hardware=//p')
    ramdisk_of $1 $2/rd.cpio
    _fs=""
    for _c in fstab.${_hw:-none} $( (cd $2 && $BB cpio -t < rd.cpio 2>/dev/null) | grep -E '^(first_stage_ramdisk/)?fstab\.' ); do
        ( cd $2 && $BB cpio -i -d "$_c" < rd.cpio 2>/dev/null )
        [ -s $2/$_c ] && { _fs=$_c; break; }
    done
    rm -f $2/rd.cpio
    [ -n "$_fs" ] || fail "the boot image's ramdisk has no fstab"
    echo $_fs
}
vendor_fstab_patch() {   # vendor device (mapped rw), fstab file name, data, meta: in place; erofs stores it flat inline
    _v=$1; _f=/etc/$(basename $2)
    case "$(fs_of $_v)" in
    erofs) ;;
    ext4)   # ext4 is written by mounting it
        _vm=/tmp/rb-vmnt; mkdir -p $_vm; run mount -t ext4 $_v $_vm || fail "cannot mount vendor"
        [ -f $_vm$_f ] || { umount $_vm; fail "vendor has no $_f"; }
        fstab_patch $_vm$_f /tmp/rb-vfstab.new "$3" "$4"; cat /tmp/rb-vfstab.new > $_vm$_f; rm /tmp/rb-vfstab.new
        umount $_vm; return ;;
    *) fail "vendor is $(fs_of $_v): not handled" ;;
    esac
    _vi=$($B/dump.erofs --path=$_f $_v 2>&1) || { echo "$_vi" >> $LOG; fail "vendor has no $_f"; }
    _vnid=$(echo "$_vi" | sed -n 's/.*NID: \([0-9]*\).*/\1/p')
    _vsz=$(echo "$_vi" | sed -n 's/^Size: \([0-9]*\).*/\1/p')
    _visz=$(echo "$_vi" | sed -n 's/^Inode size: \([0-9]*\).*/\1/p')
    _vxsz=$(echo "$_vi" | sed -n 's/.*Xattr size: \([0-9]*\).*/\1/p')
    echo "$_vi" | grep -q "Layout: 2 " && [ "$_vsz" -lt 4096 ] || fail "vendor $_f is not stored flat inline: not handled"
    _vmb=$($B/dump.erofs -s $_v | sed -n 's/^Filesystem inode metadata start block: *\([0-9]*\).*/\1/p')
    _voff=$((_vmb * 4096 + _vnid * 32 + _visz + _vxsz))
    _vw=/tmp/rb-vfstab; rm -rf $_vw; mkdir -p $_vw
    $B/dump.erofs --cat --nid=$_vnid $_v > $_vw/orig 2>>$LOG
    [ "$(stat -c %s $_vw/orig)" = "$_vsz" ] || fail "cannot read vendor $_f"
    $BB dd if=$_v bs=1 skip=$_voff count=$_vsz 2>/dev/null > $_vw/disk
    cmp -s $_vw/orig $_vw/disk || fail "vendor $_f is not where it was computed"
    fstab_patch $_vw/orig $_vw/new "$3" "$4"
    $BB dd if=$_vw/new of=$_v bs=1 seek=$_voff conv=notrunc,fsync 2>/dev/null || fail "cannot write vendor $_f"
    echo 3 > /proc/sys/vm/drop_caches
    $B/dump.erofs --cat --nid=$_vnid $_v 2>/dev/null | cmp -s - $_vw/new || fail "vendor $_f did not read back patched"
    rm -rf $_vw
}
item_boot_build() {   # in out super data meta: the zip's boot image, for the item: its command line names the super
    # partition; its ramdisk gets the patched fstab as a second cpio archive (the kernel unpacks both, the later
    # file wins), so the original ramdisk stays byte for byte
    _bi=$1; _bo=$2; _bw=/tmp/rb-ibuild; rm -rf $_bw; mkdir -p $_bw/x
    _bks=$(u32 $_bi 8); _brs=$(u32 $_bi 16); _bss=$(u32 $_bi 24); _bps=$(u32 $_bi 36)
    [ "$_bss" = 0 ] || fail "the boot image has a second stage: not handled"
    _bkp=$(( (_bks + _bps - 1) / _bps ))
    _bf=$(ramdisk_fstab $_bi $_bw/x) || exit 1
    fstab_patch $_bw/x/$_bf $_bw/fstab "$4" "$5"
    mv $_bw/fstab $_bw/x/$_bf; chmod 640 $_bw/x/$_bf
    $BB dd if=$_bi bs=$_bps skip=$((1 + _bkp)) count=$(( (_brs + _bps - 1) / _bps )) 2>/dev/null | $BB dd bs=1048576 count=$_brs iflag=count_bytes,fullblock 2>/dev/null > $_bw/rd
    # the overlay in the original's compression (the kernel takes mixed ones too, but keep it plain)
    ( cd $_bw/x && echo $_bf | $BB cpio -o -H newc 2>/dev/null | $BB gzip -9 > ../over.gz )
    _bpad=$(( (4 - _brs % 4) % 4 ))
    { cat $_bw/rd; $BB head -c $_bpad /dev/zero; cat $_bw/over.gz; } > $_bw/rd2
    _bnrs=$(stat -c %s $_bw/rd2)
    { $BB head -c $((_bps + _bkp * _bps)) $_bi; cat $_bw/rd2; $BB head -c $(( (_bps - _bnrs % _bps) % _bps )) /dev/zero; } > $_bo
    put32 $_bo 16 $_bnrs
    [ "$(u32 $_bo 16)" = $_bnrs ] || fail "cannot set the ramdisk size"
    img_set_cmdline $_bo "$(img_cmdline $_bi)"
    img_set_opt $_bo androidboot.super_partition $3
    $BB dd if=$_bo bs=$_bps skip=$((1 + _bkp)) count=$(( (_bnrs + _bps - 1) / _bps )) 2>/dev/null | $BB dd bs=1048576 count=$_brs iflag=count_bytes,fullblock 2>/dev/null | cmp -s - $_bw/rd ||
        fail "the item's ramdisk does not start with the original"
    rm -rf $_bw
}
dm_release() {   # unmount and remove every device-mapper device (TWRP's map of the super partition, a failed run's)
    for n in $($RBLP dm-list | awk '{print $1}'); do
        d=$(readlink -f /dev/block/mapper/$n 2>/dev/null)
        # an unlocked /data (rbdata...) has no link there: found by its number
        [ -n "$d" ] && [ -e "$d" ] || d=/dev/block/dm-$($RBLP dm-list | awk -v n="$n" '$1==n {sub(/.*:/, "", $2); print $2}')
        for m in $(mounts_of "$d"); do
            run umount $m || run umount -l $m
        done
        run $RBLP dm-remove $n || fail "cannot remove the mapping $n (in use?)"
    done
}
boot_too() {   # plan item: bootpart=1 (the system the boot partition starts was replaced): its new boot image there too
    grep -qx 'bootpart=1' "$1" || return 0
    b=$(dev_of boot) || fail "no boot partition"; guard $b
    is_rb_boot $b && { say "ok RobustBoot is in boot: the menu starts it"; return 0; }
    say "step Writing its boot image to the boot partition"
    write_verify $ITEMS/$2/boot.img $b
    say "ok boot holds it now (read back and compared)"
}
op_install_item() {
    plan=$1
    [ -r "$plan" ] || fail "no plan $plan"
    z=$(plan_get zip $plan); id=$(plan_get item $plan); nm=$(plan_get name $plan)
    sp=$(plan_role $plan sys); dp=$(plan_role $plan data); mp=$(plan_role $plan meta)
    say "title Install $(basename "$z") as ${nm:-$id}"
    echo "$id" | grep -qE '^[a-z0-9][a-z0-9-]{0,39}$' || fail "bad item id: $id"
    [ -r "$z" ] || fail "cannot read $z"
    [ -n "$sp" ] && [ -n "$dp" ] && [ -n "$mp" ] || fail "the plan needs partitions for sys, data and meta"
    [ -d $ITEMS/$id ] && [ "$RB_REPLACE" != 1 ] && fail "a boot item $id exists already"

    say "step Reading the zip"
    w=/tmp/rb-item; rm -rf $w; mkdir -p $w
    for f in META-INF/com/google/android/update-binary unsparse_super_empty.img dynamic_partitions_op_list boot.img; do
        $BB unzip -p "$z" $f > $w/$(basename $f) 2>>$LOG
        [ -s $w/$(basename $f) ] || fail "the zip has no $f (an Android zip with dynamic partitions is needed)"
    done
    chmod 755 $w/update-binary
    $RBLP dump $w/unsparse_super_empty.img > $w/layout || fail "the zip's super layout does not read"
    s0=$(awk '$1=="bdev" {print $3; exit}' $w/layout); s1=$(awk '$1=="bdev" {n++} $1=="bdev" && n==2 {print $3}' $w/layout)
    b1=$(awk '$1=="bdev" {n++} $1=="bdev" && n==2 {print $2}' $w/layout)
    say "ok layout: $(awk '$1=="bdev" {printf "%s %d MiB  ", $2, $3/1048576}' $w/layout)"
    mkdir -p $w/rd; fsn=$(ramdisk_fstab $w/boot.img $w/rd) || exit 1
    od_=$(fstab_dev $w/rd/$fsn /data); om_=$(fstab_dev $w/rd/$fsn /metadata)
    [ -n "$od_" ] || fail "its fstab mounts no by-name partition at /data"
    [ ${#dp} -le ${#od_} ] || fail "the data partition's name must be at most ${#od_} characters (it replaces $od_ in place)"
    [ -z "$om_" ] || [ ${#mp} -le ${#om_} ] || fail "the metadata partition's name must be at most ${#om_} characters (it replaces $om_)"
    say "ok its fstab: /data on $od_${om_:+, /metadata on $om_} ($fsn); the item uses $dp${om_:+ and $mp}"

    # partitions: made now, or there already from an earlier run (all of them, else the plan does not fit the disk)
    plan_parts $plan
    pre_format
    sd=$(dev_of $sp) || fail "no partition $sp"; guard $sd
    dd_=$(dev_of $dp) || fail "no partition $dp"; guard $dd_
    md_=$(dev_of $mp) || fail "no partition $mp"; guard $md_
    ssz=$(size_of $sd)
    [ $ssz -ge $((s0 + ${s1:-0})) ] || fail "$sp is $((ssz / 1048576)) MiB; the zip's layout needs $(((s0 + ${s1:-0}) / 1048576)) MiB"

    say "step Preparing $sp"
    unmount_dev $sd
    dm_release
    L0=$($RBLP window $sd 0 $s0) || fail "loop device"
    # the empty layout is written through the window: the installer checks that its block device is that size
    run $RBLP init-from $L0 $w/unsparse_super_empty.img || fail "cannot write the zip's empty layout"
    L1=""; [ -n "$s1" ] && { L1=$($RBLP window $sd $s0 $s1) || fail "loop device"; }
    : > $w/boot.out
    fake_byname
    ln -sf $L0 $f/system; [ -n "$L1" ] && ln -sf $L1 $f/$b1; ln -sf $w/boot.out $f/boot
    say "ok windows: system = $L0 ($((s0 / 1048576)) MiB)${L1:+, $b1 = $L1 ($((s1 / 1048576)) MiB at $((s0 / 1048576)) MiB)}"

    lock_others "$sp" "$dp" "$mp"
    say "step Running the zip's installer"
    say "watch $(disk_of $sd)"
    run_updater "$z" $f; r=$?
    [ $r = 0 ] && { run_extras $f || r=$?; }
    sync
    unlock_parts
    # whatever the result: the installer's mappings and the windows go, the phone's own super is mapped again
    for n in $($RBLP dm-list | awk '{print $1}'); do run $RBLP dm-remove $n; done
    losetup -d $L0; [ -n "$L1" ] && losetup -d $L1
    run $RBLP map $(dev_of system) || say "ok (the phone's own system could not be mapped again)"
    [ $r = 0 ] || fail "the installer stopped with error $r (see the log)"
    [ -s $w/boot.out ] || fail "the installer wrote no boot image"
    say "ok installed into $sp"

    say "step Making $sp stand alone"
    run $RBLP flatten $sd $sp $s0 || fail "flatten failed"
    $RBLP dump $sd > $w/new-layout || fail "the new layout does not verify"
    grep -q "^bdev $sp " $w/new-layout && [ "$(grep -c '^bdev' $w/new-layout)" = 1 ] || fail "the new layout is not one block device"
    say "ok one block device; $(grep -c '^part' $w/new-layout) partitions"

    say "step Checking every partition"
    for n in $($RBLP dm-list | awk '{print $1}'); do case $n in i-*) run $RBLP dm-remove $n ;; esac; done
    $RBLP map $sd i- rw > $w/maps || fail "cannot map the new partitions"
    for pn in $(awk '$1=="part" {print $2}' $w/new-layout); do
        d=$(awk -v n="i-$pn" '$2==n {print $3}' $w/maps)
        t=$(fs_of $d)
        case $t in
        erofs) run $B/fsck.erofs $d || fail "$pn: erofs check failed" ;;
        ext4) ext4_check $d || fail "$pn: ext4 check failed" ;;
        *) fail "$pn: unknown filesystem '$t'" ;;
        esac
        echo "sha256 $pn $(sha256sum $d | cut -d' ' -f1)" >> $LOG
    done
    say "ok every filesystem checks clean (sha256 in the log)"

    say "step Pointing it at its own data"
    vd=$(awk '$2=="i-vendor" {print $3}' $w/maps)
    [ -n "$vd" ] || fail "no vendor partition"
    vendor_fstab_patch $vd $fsn $dp $mp
    for n in $(awk '{print $2}' $w/maps); do run $RBLP dm-remove $n; done
    # the item is made aside and moved into place last: a failed run leaves no half item in the boot menu
    ni=$w/new-item; mkdir -p $ni
    item_boot_build $w/boot.out $ni/boot.img $sp $dp $mp
    h=$(sha256sum $ni/boot.img | cut -d' ' -f1)
    # what it uses: its own partitions, and the phone's that its fstab mounts (shared with the other systems)
    uses="$sp:sys${om_:+,$mp:meta},$dp:data"
    for x in $(awk '$1 !~ /^#/ && $1 ~ /by-name\// {print $1 "|" $2}' $w/rd/$fsn | sort -u); do
        pn=$(echo "${x%%|*}" | sed 's#.*/by-name/##'); mt=${x#*|}
        case $mt in /data|/metadata|/boot|/recovery|/misc) continue ;; /cache) r=cache ;; *) r=fw ;; esac
        case ",$uses," in *",$pn:"*) ;; *) uses="$uses,$pn:$r" ;; esac
    done
    cat > $ni/item <<EOF
name=${nm:-$id}
kind=android
kernel=$(kver_of $ni/boot.img)
where=Internal eMMC (its own partitions)
uses=$uses
sha256=$h
EOF
    store_item $id $ni $h
    say "ok /data -> $dp${om_:+, /metadata -> $mp}; super -> $sp"
    boot_too $plan $id
    rm -rf $w
    install_finish "${nm:-$id} is a boot item"
}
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
    kind=""
    if [ -n "$dp" ]; then
        mkdir -p /tmp/rb-hd
        mount_data -o ro $(dev_of $dp) /tmp/rb-hd && { [ -d /tmp/rb-hd/.stowaways ] && kind=hybris; umount /tmp/rb-hd; }
    fi
    sp=$(map_to system)
    if [ -z "$kind" ] && [ -n "$sp" ] && [ -n "$dp" ]; then   # Android before dynamic partitions: build.prop at its top
        mkdir -p /tmp/rb-hs
        mount -t ext4 -o ro $(dev_of $sp) /tmp/rb-hs 2>/dev/null &&
            { [ -f /tmp/rb-hs/build.prop ] || [ -f /tmp/rb-hs/system/build.prop ]; } && kind=android
        umount /tmp/rb-hs 2>/dev/null
    fi
    case $kind in
    hybris) hybris_adapt $w/boot.out $ni/boot.img $(dev_of $dp); uses="$dp:data$HUSES" ;;
    android) legacy_adapt $w/boot.out $ni/boot.img $sp $dp; uses="$sp:sys,$dp:data"
             say "ok its fstab mounts $sp as /system and $dp as /data" ;;
    *) fail "the installed system is of a kind RobustBoot cannot point at other partitions yet (known: hybris, Android 9 and older)" ;;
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
    store_item $id $ni $h
    boot_too $plan $id
    rm -rf "${w:?}"
    install_finish "${nm:-$id} is a boot item"
}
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
    say "done ${nm:-Ubuntu Touch} is a boot item"
}
# keep: the user's files stay and open from now on without this system (rb-saved.sh); its data partition is not touched
op_delete_item() {   # id [free [keep]]: the boot item goes; with free, its partitions go too
    # free: each partition only this system uses is quick-formatted (its data is gone); one RobustBoot made is then
    # removed from the table, its space left unallocated. The phone's own partitions stay (formatted): the bootloader
    # and fastboot know them by name. Shared, firmware, identity and protected partitions are never touched.
    id=$1; it=$ITEMS/$id/item
    [ -n "$id" ] && [ -f "$it" ] || fail "no boot item $id"
    nm=$(sed -n 's/^name=//p' $it)
    say "title Delete $nm"
    b=$(dev_of boot) && ! is_rb_boot $b && [ "$(sha256sum < $ITEMS/$id/boot.img | cut -d' ' -f1)" = \
        "$(sha_first $b $(stat -c %s $ITEMS/$id/boot.img))" ] &&
        fail "$nm is in the boot partition: the phone starts it. Install RobustBoot to boot first"
    fmt="" rm_="" odisk="" kept=""
    # RobustBoot's own store (items, settings, made list, table snapshots) lives on this partition: never emptied
    store=$(blk "$($BB df $ITEMS 2>/dev/null | awk 'NR==2 {print $1}')" 2>/dev/null)
    if [ "$2" = free ]; then
        for u in $(sed -n 's/^uses=//p' $it | tr ',' ' '); do
            pn=${u%%:*}
            [ "${u#*:}" = fw ] && continue
            [ "$(class_of $pn)" = other ] || continue
            o=""; for x in $ITEMS/*/item; do
                [ "$x" = "$it" ] && continue
                sed -n 's/^uses=//p' $x | tr ',' '\n' | grep -q "^$pn:" && o=$(sed -n 's/^name=//p' $x)
            done
            [ -n "$o" ] && { say "ok $pn: $o uses it too, kept"; continue; }
            d=$(dev_of $pn) || continue
            if [ "$3" = keep ] && [ "${u#*:}" = data ]; then
                w_=$(sh /system/bin/rb-saved.sh can $pn) || fail "its files cannot be kept: $w_. Nothing was deleted"
                kept="$kept $pn"; continue
            fi
            [ -n "$store" ] && [ "$(blk $d)" = "$store" ] &&
                { say "ok $pn: RobustBoot keeps its boot items and settings there, kept"; continue; }
            fmt="$fmt $pn"
            grep -qx "$pn" $MADE 2>/dev/null || continue
            dk_=$(disk_of $d); [ -z "$odisk" ] || [ "$odisk" = "$dk_" ] || fail "its partitions are on two disks"
            odisk=$dk_; rm_="$rm_ $pn"
        done
        # before anything is deleted: the keys, kept and read back
        for pn in $kept; do
            say "step Keeping your files in $pn"
            w_=$(sh /system/bin/rb-saved.sh keep $pn "$nm") || fail "its files cannot be kept: $w_. Nothing was deleted"
            say "ok they open without $nm from now on, for anyone who holds this phone"
        done
        [ -n "$kept" ] || case "$fmt " in *" userdata "*) meta_check ;; esac
        for pn in $kept; do   # its apps and settings are of no use without it; where this kernel may write there
            [ "$pn" = userdata ] && m_=/data || m_=/mnt/rbos/$pn
            grep -q " $m_ [^ ]* rw" /proc/mounts && [ -d $m_/media ] || { say "ok its apps' data stays too (read-only here)"; continue; }
            say "step Removing its apps and settings"; prune $m_ ""; sync; say "ok only your files are left"
        done
        for pn in $fmt; do
            d=$(dev_of $pn); guard $d
            say "step Formatting $pn"; unmount_dev $d
            # internal storage must not be left without a file system: nothing could be stored there until the next system
            if [ "$pn" = userdata ]; then
                mkfs_on $d f2fs-android || fail "mkfs failed on userdata"
                remove_meta_key; rm -f /tmp/rb-data-locked /tmp/rb-data-plain
                mount_plain_data $d || say "ok note: /data could not be mounted now (see the log)"
            else fs_format $d none; fi
            say "ok $pn is empty"
        done
        [ -n "$rm_" ] && { say "step Removing its partitions"; part_delete $odisk $id $rm_; }
    fi
    rm -rf "${ITEMS:?}/${id:?}"
    # the default went with it: the first system left becomes the default (none left: no default)
    if [ "$(get_setting boot_default)" = "$id" ]; then
        nd=""; for x in $ITEMS/*/item; do [ -f "$x" ] && { nd=$(basename $(dirname $x)); break; }; done
        set_setting boot_default "$nd"
        [ -n "$nd" ] && say "ok $(sed -n 's/^name=//p' $ITEMS/$nd/item) is the default now"
    fi
    say "done $nm is deleted${kept:+; your files stay in:$kept}${fmt:+; emptied:$fmt}${rm_:+; unallocated now:$rm_}"
}
op_delete_snapshot() {
    say "title Delete a snapshot"
    case "$1" in */RobustBoot-backup/?*) ;; *) fail "not a snapshot folder: $1" ;; esac
    [ -f "$1/SHA256SUMS" ] || fail "no SHA256SUMS in $1: not a snapshot"
    say "step Deleting $(basename "$1")"
    rm -rf "$1" || fail "cannot delete $1"
    sync
    say "done deleted"
}

mnt_of() { mounts_of "$1" | tail -1; }
encrypted_by() {   # partition: a system's metadata encryption has it (its key in that system's meta partition)
    for it in $ITEMS/*/item; do
        [ -f "$it" ] || continue
        u=$(sed -n 's/^uses=//p' $it); case ",$u," in *",$1:data,"*) ;; *) continue ;; esac
        mp=$(echo "$u" | tr ',' '\n' | sed -n 's/:meta$//p' | head -1); [ -n "$mp" ] || continue
        md=$(dev_of $mp) || continue; tm=/tmp/rb-meta.$$; mkdir -p $tm
        if mount -t ext4 -o ro $md $tm 2>/dev/null; then
            [ -e $tm/vold/metadata_encryption/key ] && k=1 || k=""
            umount $tm
            [ -n "$k" ] && { echo "$1 is encrypted by $(sed -n 's/^name=//p' $it) (its key is in $mp): only that system can read it. Its files are safe; RobustBoot sees them as random data."; rmdir $tm; return; }
        fi
        rmdir $tm
    done
}
mounted_by_hand() { grep -qx "$1" /tmp/rb-mounted 2>/dev/null || echo "$1" >> /tmp/rb-mounted; }   # rb-model.sh lists it in Storage
op_mount() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Mount $1"
    [ -n "$(mnt_of $d)" ] && { mounted_by_hand "$1"; say "done already mounted at $(mnt_of $d)"; return; }
    f=$(fs_of $d)
    [ -n "$f" ] || { why=$(encrypted_by $1); fail "${why:-$1 holds no filesystem}"; }
    # where the fstab mounts this partition (userdata is /data there), else /mnt/rb/<name>
    mp=$(awk -v n="/$1" -v b="/by-name/$1" '$2==n || $1 ~ b"$" {print $2; exit}' $(ls /etc/fstab /etc/recovery.fstab 2>/dev/null) /dev/null)   # awk stops at a file that is missing
    mp=${mp:-/mnt/rb/$1}
    # a partition the write guard keeps read-only in the kernel (protected, identity, unknown: rb-part-class.sh) is
    # mounted read-only; ext4 also with noload, so its journal is not replayed (that would be a write, refused)
    if [ "$($BB blockdev --getro $d 2>/dev/null)" = 1 ]; then
        o=ro; [ "$f" = ext4 ] && o=ro,noload
        mkdir -p $mp; run mount -t $f -o $o $d $mp || fail "mount failed (see the log)"
        mounted_by_hand "$1"
        say "done mounted read-only at $mp (the write guard keeps $1 read-only)"
        return
    fi
    mkdir -p $mp; run k_mount $f $d $mp || fail "mount failed (see the log)"
    mounted_by_hand "$1"
    say "done mounted at $mp, listed in Storage"
}
# usb-drive on|off: the SD card as an ordinary USB drive on the computer (mass storage beside adb, any system reads it).
# One side at a time: a card written by two at once is ruined, so the phone lets go of it first. /data cannot be shown this
# way: it is encrypted, and the phone runs on it.
UDG=/config/usb_gadget/g1; UDF=$UDG/functions/mass_storage.rb; UDS=/tmp/rb-usb-drive
usb_detach() { : > /tmp/rb-usb-hold; echo "" > $UDG/UDC 2>/dev/null; sleep 1; }      # (rb-adbd.sh attaches it again
usb_attach() { rm -f /tmp/rb-usb-hold; }                                             #  once the hold is gone)
op_usb_drive() {
    trap '' HUP PIPE; exec </dev/null   # asked for over the very cable it lets go of: it must finish all the same
    mp=$(sed -n 's/^STORAGE_SD=//p' /rb/device.env)
    case $1 in
    on)
        say "title The SD card as a USB drive"
        [ -s $UDS ] && { say "done it is one already"; return; }
        [ -d $UDG ] || fail "no USB gadget (is adb running?)"
        c=""; for bd in /sys/block/mmcblk*; do [ "$(cat $bd/device/type 2>/dev/null)" = SD ] && c=$(basename $bd); done
        [ -n "$c" ] || fail "no SD card"
        # a card that also holds a system's partitions: only its storage partition is shown
        sd_=$c; for pp in /sys/block/$c/$c*; do
            pn=$(sed -n 's/^PARTNAME=//p' $pp/uevent 2>/dev/null)
            [ -n "$pn" ] && cat $ITEMS/*/item 2>/dev/null | sed -n 's/^uses=//p' | tr ',' '\n' | grep -q "^$pn:" && sd_=""
        done
        if [ -z "$sd_" ]; then
            sd_=$(awk -v m="$mp" '$2 == m {sub(".*/", "", $1); print $1; exit}' /proc/mounts)
            [ -n "$sd_" ] || fail "a system lives on this card and its storage is not mounted: mount it first"
            say "ok only $sd_: the rest of the card holds a system"
        fi
        say "step Letting go of the card"
        for pp in /sys/block/$c/$c* /sys/block/$c; do [ -e $pp/dev ] || continue; d=/dev/block/$(basename $pp)
            [ "$sd_" = "$c" ] || [ "$(basename $pp)" = "$sd_" ] || continue
            for m in $(mounts_of $d); do run umount "$m" || fail "the card is in use ($m)"; done; done
        say "ok unmounted"
        # as a fixed drive: from a "removable" one a Mac takes the card out again within seconds (2026-12-24)
        say "step Showing it to the computer"
        usb_detach
        if ! { mkdir -p $UDF && echo 0 > $UDF/lun.0/removable && echo 0 > $UDF/lun.0/ro && echo /dev/block/$sd_ > $UDF/lun.0/file &&
               { [ -e $UDG/configs/b.1/f2 ] || ln -s $UDF $UDG/configs/b.1/f2; }; } 2>>$LOG; then
            rm -f $UDG/configs/b.1/f2; rmdir $UDF 2>/dev/null; usb_attach; run sh $0 mount-storage sd
            fail "this kernel cannot show a drive over USB (mass storage)"
        fi
        echo $sd_ > $UDS; usb_attach
        say "done the computer sees the card as a drive. Eject it there before switching this off" ;;
    off)
        say "title The SD card back to the phone"
        [ -s $UDS ] || { say "done it was not shown"; return; }
        say "step Taking it from the computer"
        usb_detach; rm -f $UDG/configs/b.1/f2; echo "" > $UDF/lun.0/file 2>/dev/null; rmdir $UDF 2>/dev/null
        rm -f $UDS; usb_attach; sync; echo 3 > /proc/sys/vm/drop_caches
        # the computer may have made a new table on it
        c=$(for bd in /sys/block/mmcblk*; do [ "$(cat $bd/device/type 2>/dev/null)" = SD ] && basename $bd; done)
        [ -n "$c" ] && { $BB blockdev --rereadpt /dev/block/$c 2>/dev/null; sleep 1; }
        ( op_mount_storage sd ) || true ;;
    *) fail "usage: usb-drive on|off" ;;
    esac
}
# fastbootd (core/rb-fastbootd): a second function on the cable, next to adb. on | off
FBD=/dev/usb-ffs/fastboot; FBO=/tmp/rb-fastbootd.on
fbd_gone() {   # its function out of the gadget: with nobody behind it the whole gadget, adb too, would stop
    usb_detach
    for _p in $(pidof rb-fastbootd); do kill $_p 2>/dev/null; done
    rm -f $UDG/configs/b.1/f3; $BB umount $FBD 2>/dev/null; rmdir $UDG/functions/ffs.fastboot 2>/dev/null
    rm -f $FBO /tmp/rb-fastboot.img; usb_attach
}
op_fastbootd() {
    trap '' HUP PIPE; exec </dev/null
    case $1 in
    on)
        say "title fastboot"
        [ -d $UDG ] || fail "no USB gadget (is adb running?)"
        [ -e $FBO ] && pidof rb-fastbootd >/dev/null && { say "done fastboot is on already"; return; }
        say "step Adding it to the cable"
        fbd_gone; usb_detach; : > /tmp/rb-fastbootd.log
        if ! { mkdir -p $UDG/functions/ffs.fastboot $FBD && $BB mount -t functionfs fastboot $FBD; } 2>>$LOG; then fbd_gone; fail "this kernel has no room for a second USB function"; fi
        # as much at a time as memory allows; the computer cuts a larger image into pieces by itself
        _m=$(awk '/^MemAvailable/ {m = int($2 / 1024 / 3); print (m > 512 ? 512 : m < 32 ? 32 : m)}' /proc/meminfo)
        RB_FASTBOOT_MAX=$(printf '0x%x' $((_m * 1048576))) $BB setsid $B/rb-fastbootd usb $FBD </dev/null >> $LOG 2>&1 &
        _i=0; while [ ! -e $FBD/ep2 ] && [ $_i -lt 30 ]; do sleep 0.1; _i=$((_i + 1)); done
        if [ ! -e $FBD/ep2 ] || ! ln -s $UDG/functions/ffs.fastboot $UDG/configs/b.1/f3 2>>$LOG; then fbd_gone; fail "fastboot did not start (see the log)"; fi
        : > $FBO; usb_attach
        say "done fastboot is on, next to adb" ;;
    off) say "title fastboot"; fbd_gone; say "done fastboot is off" ;;
    *) fail "usage: fastbootd on|off" ;;
    esac
}
# The partitions inside super, for fastboot: create|resize <name> <bytes>, delete <name>, flash <name> <image>, new <super_empty>
lp_others() { $RBLP dump $1 2>/dev/null | awk -v n="$lpn" '($1 == "part" || $1 == "extent") && $2 != n'; }
op_lp() {
    _s=$(super_part); sd_=$(dev_of "$_s") || fail "this phone has no super"
    guard $sd_; w_=$1; lpn=$2
    say "title Partitions in $_s"
    say "step Letting go of them"; super_unmap; : > /tmp/rb-super-open   # (mapped again when rb-do ends: super_back)
    case $w_ in
    create|resize|delete) say "step $w_ $lpn"
        # the table as it is, to put back should any other partition change with it (the first 1 MiB holds only the table)
        run $BB dd if=$sd_ of=/tmp/rb-lp.head bs=1048576 count=1 || fail "the table could not be read"
        lp_others $sd_ > /tmp/rb-lp.was
        run $RBLP $w_ $sd_ "$lpn" $3 || fail "$(tail -1 $LOG | sed 's/^rb-lp: //')"
        lp_others $sd_ > /tmp/rb-lp.now
        cmp -s /tmp/rb-lp.was /tmp/rb-lp.now || { run $BB dd if=/tmp/rb-lp.head of=$sd_ bs=1048576 conv=notrunc,fsync; fail "another partition would have changed: the table was put back as it was"; }
        case $w_ in create) say "done $lpn made" ;; resize) say "done $lpn resized" ;; *) say "done $lpn deleted" ;; esac ;;
    new) run $RBLP init-from $sd_ "$2" || fail "$(tail -1 $LOG | sed 's/^rb-lp: //')"; say "done $_s has the new, empty layout" ;;
    flash)
        run $RBLP map $sd_ "" rw || fail "the partitions do not map"
        d=$(readlink -f /dev/block/mapper/$lpn); [ -b "$d" ] || fail "$lpn has no size yet"
        sz=$(stat -c %s "$3"); sp=""
        [ "$($BB od -An -tx4 -N4 "$3" | tr -d ' ')" = ed26ff3a ] && { sp=1; sz=$($B/rb-simg size "$3" 2>>$LOG) || fail "a damaged sparse image"; }
        [ "$sz" -le "$(size_of $d)" ] || fail "the image is $sz bytes, $lpn only $(size_of $d)"
        say "step Writing $lpn, then comparing"; $BB blockdev --setrw $d 2>/dev/null
        if [ -n "$sp" ]; then run $B/rb-simg write "$3" $d || fail "$(tail -1 $LOG)"; else write_verify "$3" $d; fi
        say "done $lpn written and read back" ;;
    esac
}
op_mount_storage() {   # sd | usb: the card's (or drive's) first partition with files, at the storage path
    case $1 in
    sd)  mp=$(sed -n 's/^STORAGE_SD=//p' /rb/device.env); what="SD card" ;;
    usb) mp=$(sed -n 's/^STORAGE_USB=//p' /rb/device.env); what="USB drive" ;;
    *) fail "mount-storage sd or usb" ;;
    esac
    say "title Mount the $what"
    [ -n "$mp" ] || fail "this phone has no $what path (device.env)"
    grep -q " $mp " /proc/mounts && { say "done already mounted at $mp"; return; }
    [ $1 = sd ] && [ -s /tmp/rb-usb-drive ] && fail "the computer has the card (ADB > SD card as a USB drive): switch that off first"
    for bd in /sys/block/*; do
        n=$(basename $bd)
        case $1 in
        sd)  [ "$(cat $bd/device/type 2>/dev/null)" = SD ] || continue ;;
        usb) case $n in sd*) ;; *) continue ;; esac ;;
        esac
        say "step Looking at $n"
        for pp in $bd/$n* $bd; do   # its partitions, then the whole disk (a card with no table)
            [ -e $pp/dev ] || continue
            d=/dev/block/$(basename $pp); [ -e $d ] || continue
            pn=$(sed -n 's/^PARTNAME=//p' $pp/uevent 2>/dev/null)
            [ -n "$pn" ] && cat $ITEMS/*/item 2>/dev/null | sed -n 's/^uses=//p' | tr ',' '\n' | grep -q "^$pn:" && continue
            t=$($B/blkid -o value -s TYPE $d 2>/dev/null)
            k_card_fs "$t" || continue
            [ -n "$(mnt_of $d)" ] && umount "$(mnt_of $d)" 2>/dev/null   # an extra storage at /mnt/rb: moved here
            mkdir -p "$mp"
            run k_mount $t $d "$mp" && { grep -q "^[^ ]* $mp [^ ]* ro" /proc/mounts && ro_=", only to read"; say "done $(basename $d) ($t${pn:+, $pn}) mounted at $mp$ro_"; return; }
        done
    done
    fail "no $what with a readable partition (FAT32, exFAT, NTFS, ext4 or f2fs): is it inserted?"
}
op_unmount() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Unmount $1"
    unmount_dev $d; [ -z "$(mnt_of $d)" ] || fail "still in use"
    [ -f /tmp/rb-mounted ] && { grep -vx "$1" /tmp/rb-mounted > /tmp/rb-mounted.n; mv /tmp/rb-mounted.n /tmp/rb-mounted; }
    say "done unmounted"
}
op_repair() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Repair $1"; guard $d
    f=$(fs_of $d); storage_was $d; unmount_dev $d
    say "step Checking its $f filesystem"
    case $f in
    ext4|ext3|ext2) run $B/e2fsck -fy $d; r=$?; [ $r -le 1 ] || fail "e2fsck: errors left (code $r)" ;;
    f2fs)  run $B/fsck.f2fs -f -y $d || fail "fsck.f2fs failed" ;;
    vfat)  run $B/fsck.fat -a $d || fail "fsck.fat failed" ;;
    exfat) run $B/fsck.exfat -y $d || fail "fsck.exfat failed" ;;
    *) fail "no repair tool for ${f:-raw data}" ;;
    esac
    storage_again $d
    say "done $(basename $1) checked and repaired"
}
# resize.f2fs is fsck.f2fs called by that name (f2fs-tools picks the tool by its name): grows an unmounted f2fs
f2fs_grow() {
    ln -sf $B/fsck.f2fs /tmp/resize.f2fs
    run $B/fsck.f2fs -f -y $1; run /tmp/resize.f2fs $1; _r=$?
    rm -f /tmp/resize.f2fs
    [ $_r = 0 ] && run $B/fsck.f2fs -f $1
}
# resize-part <name> <bytes> <keep|ext4|f2fs|vfat|exfat|f2fs-android>: a partition made smaller or larger, its files
# kept (ext4, f2fs) or formatted. Smaller: as a shrink of the partition planner (the room after it becomes free).
# Larger: into the unallocated space right after it; its entry keeps its number, start, name, type and id.
# An SD card or USB drive as phones and cameras format them: an MBR table, partitions without names. One of its (up to 4)
# primary partitions gets another size: its entry's sector count, nothing else in the table but its type.
byte() { $BB od -An -tu1 -j$2 -N1 "$1" | tr -d ' '; }
put() { printf "$(printf '\\%03o' $3)" | $BB dd of="$1" bs=1 seek=$2 conv=notrunc 2>>$LOG; }   # file, offset, byte
mbr_disk() { [ "$(byte $1 510)" = 85 ] && [ "$(byte $1 511)" = 170 ] && [ "$(byte $1 450)" != 238 ]; }   # 238: a GPT's stand-in
op_resize_mbr() {   # device bytes fs|keep
    d=$1; nfs=$3; b=$(basename $d); disk=$(disk_of $d); dk=/dev/block/$disk; own=$(sed -n 's/^DISK=//p' /rb/device.env | tr -d '"')
    case $disk in mmcblk[0-9]|sd[a-z]) ;; loop[0-9]*) [ "$RB_TEST" = 1 ] || fail "unknown disk $disk" ;; *) fail "unknown disk $disk" ;; esac
    [ "$(basename "$own")" != $disk ] || fail "this is the phone's own disk"
    num=$(cat /sys/class/block/$b/partition); st=$(cat /sys/class/block/$b/start); sz=$(cat /sys/class/block/$b/size)
    [ $num -le 4 ] || fail "$b is inside an extended partition: not handled"
    at=$((446 + 16 * (num - 1))); m=/tmp/rb-mbr; $BB dd if=$dk of=$m bs=512 count=1 2>>$LOG
    case $(byte $m $((at + 4))) in 5|15|133) fail "$b is an extended partition: not handled" ;; esac
    [ "$(u32 $m $((at + 8)))" = $st ] && [ "$(u32 $m $((at + 12)))" = $sz ] || fail "the table on the card and the kernel's do not match: take the card out and put it in again"
    newsec=$(( $2 / 512 / 2048 * 2048 ))
    [ $newsec -ge 2048 ] || fail "1 MiB at least"
    lim=$(cat /sys/class/block/$disk/size); [ $lim -le 4294967295 ] || lim=4294967295
    for i in 0 1 2 3; do o=$(u32 $m $((446 + 16 * i + 8))); [ $o -gt $st ] && [ $o -lt $lim ] && lim=$o; done
    [ $((st + newsec)) -le $lim ] || fail "only $(( (lim - st) / 2048 )) MiB fit there"
    [ $newsec = $sz ] && fail "it is $((sz / 2048)) MiB already"
    f=$(fs_of $d)
    case $nfs in keep) [ "$f" = ext4 ] || fail "${f:-raw data}: its files cannot be kept; choose a filesystem to format it with" ;;
        ext4) ty=131 ;; f2fs) ty=131 ;; vfat) ty=12 ;; exfat) ty=7 ;; *) fail "unknown filesystem $nfs" ;; esac
    say "step Unmounting $b"
    unmount_dev $d; grep -qE "^/dev/(block/)?$b " /proc/mounts && fail "it is still in use"
    if [ $nfs = keep ]; then
        say "step Checking its filesystem"; run $B/e2fsck -f -y $d; [ $? -le 1 ] || fail "e2fsck could not repair it: nothing changed"
        [ $newsec -gt $sz ] || { say "step Moving its files together"; run $B/resize2fs $d $((newsec / 2))K || fail "its files do not fit in $((newsec / 2048)) MiB: nothing changed"; }
    fi
    say "step Writing the partition table"
    mkdir -p /cache/robustboot/gpt; snap=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S).mbr; cp $m $snap; cp $m $m.new
    for i in 0 1 2 3; do put $m.new $((at + 12 + i)) $(( newsec >> (8 * i) & 255 )); done
    put $m.new $((at + 5)) 254; put $m.new $((at + 6)) 255; put $m.new $((at + 7)) 255   # the old-style end: "see the count"
    [ $nfs = keep ] || put $m.new $((at + 4)) $ty
    [ "$(stat -c %s $m.new)" = 512 ] && [ "$(u32 $m.new $((at + 12)))" = $newsec ] && mbr_disk $m.new || fail "the new table is not right: nothing was written"
    $BB dd if=$m.new of=$dk bs=512 count=1 conv=notrunc,fsync 2>>$LOG || fail "the table was not written (the one before: $snap)"
    [ "$($BB dd if=$dk bs=512 count=1 2>/dev/null | sha256sum)" = "$(sha256sum < $m.new)" ] || fail "the table reads back differently (the one before: $snap)"
    say "ok $((sz / 2048)) -> $((newsec / 2048)) MiB"
    run $B/partx -u --nr $num $dk; [ "$(cat /sys/class/block/$b/size)" = $newsec ] || fail "the kernel still sees the old size: restart, then format it"
    if [ $nfs = keep ]; then
        [ $newsec -lt $sz ] || { say "step Filling the new space"; run $B/resize2fs $d || fail "resize2fs failed"; }
        run $B/e2fsck -f -n $d || fail "it does not check clean"
    else say "step Formatting as $nfs"; mkfs_on $d $nfs || fail "mkfs failed (see the log)"; check_mount $d $nfs || fail "the new filesystem does not mount"; fi
    say "done $b is $((newsec / 2048)) MiB$([ $nfs = keep ] && echo ", files kept")"
}
op_resize_part() {
    pn=$1; want=$2; nfs=$3
    d=$(dev_of "$pn") || fail "no partition $pn"
    case $pn in /dev/*) say "title Resize $(basename $d)"; mbr_disk /dev/block/$(disk_of $d) || fail "$(basename $d) has no name in its table: not handled"
        op_resize_mbr $d "$want" "$nfs"; return ;; esac
    say "title Resize $pn"; self_part "$pn" table
    [ "$pn" = cache ] && fail "cache holds RobustBoot's systems list and settings: it stays as it is"
    [ "$(class_of $pn)" = other ] || fail "$pn is critical: the phone needs it as it is"
    grep -E "^keep[[:space:]]" $PCONF | tr ' \t' '\n\n' | grep -qx "$pn" && fail "$pn holds firmware the phone needs to run"
    guard $d
    disk=$(disk_of $d); dk=/dev/block/$disk; b=$(basename $d)
    num=$(cat /sys/class/block/$b/partition); st=$(cat /sys/class/block/$b/start); sz=$(cat /sys/class/block/$b/size)
    newsec=$(( want / 512 / 2048 * 2048 ))
    [ $newsec -ge 2048 ] || fail "1 MiB at least"
    [ $newsec = $sz ] && fail "$pn is $((sz / 2048)) MiB already"
    case $nfs in keep|ext4|f2fs|f2fs-android|vfat|exfat) ;; *) fail "unknown filesystem $nfs" ;; esac
    if [ $newsec -lt $sz ]; then
        printf 'disk=%s\nshrink=%s %s %s\n' $disk $pn $((newsec * 512)) $nfs > /tmp/rb-resize.plan
        part_apply /tmp/rb-resize.plan
        say "done $pn is $((newsec / 2048)) MiB; $(( (sz - newsec) / 2048 )) MiB after it is unallocated"
        return
    fi
    # larger: only into unallocated space right after it
    nxt=$($SGD -p $dk | awk -v e=$((st + sz)) '$1 ~ /^[0-9]+$/ && $2 >= e {print $2}' | sort -n | head -1)
    lastu=$($SGD -p $dk | sed -n 's/.*last usable sector is \([0-9]*\).*/\1/p')
    lim=${nxt:-$((lastu + 1))}
    [ $((st + newsec)) -le $lim ] || fail "only $(( (lim - st) / 2048 )) MiB fit: after that, the next partition starts"
    f=$(fs_of $d)
    if [ "$nfs" = keep ]; then
        case $f in ext4|f2fs) ;; *) fail "$pn is ${f:-raw data}: its files can be kept only on ext4 or f2fs (format it instead)" ;; esac
    fi
    say "step Unmounting $pn"
    unmount_dev $d; [ -z "$(mounts_of $d)" ] || fail "$pn is still mounted"
    say "ok"
    say "step Saving the partition table"
    mkdir -p /cache/robustboot/gpt; snap=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S).gpt
    run $SGD --backup=$snap $dk || fail "cannot save the table"
    max=$($SGD -p $dk | sed -n 's/.*holds up to \([0-9]*\) entries.*/\1/p')
    gpt_entries $dk > /tmp/rb-gpt.before || fail "cannot read the table"
    say "ok $snap"
    say "step Writing the partition table"
    tc=$($SGD -i $num $dk | sed -n 's/^Partition GUID code: \([^ ]*\).*/\1/p')
    ug=$($SGD -i $num $dk | sed -n 's/^Partition unique GUID: \([^ ]*\).*/\1/p')
    at=$($SGD -i $num $dk | sed -n 's/^Attribute flags: \([0-9a-fA-F]*\).*/\1/p')
    [ "$at" = 0000000000000000 ] || fail "$pn has attribute flags $at: not handled"
    run $SGD -d $num -n $num:$st:$((st + newsec - 1)) -t $num:$tc -u $num:$ug -c $num:$pn $dk ||
        fail "sgdisk refused the change (the table is unchanged)"
    $SGD -v $dk >> $LOG 2>&1; $SGD -v $dk | grep -q "No problems found" || fail "the new table does not verify (saved table: $snap)"
    gpt_entries $dk > /tmp/rb-gpt.after || fail "cannot read the new table (saved table: $snap)"
    n=0
    while read -r i hex; do
        [ "$i" = $num ] && continue
        [ "$(sed -n "${i}p" /tmp/rb-gpt.after)" = "$i $hex" ] || fail "entry $i changed (saved table: $snap)"
        n=$((n + 1))
    done < /tmp/rb-gpt.before
    [ $n = $((max - 1)) ] || fail "compared $n entries, expected $((max - 1))"
    say "ok verified; the other $n entries are unchanged byte for byte"
    say "step Telling the kernel"
    [ "$(cat /sys/class/block/$b/size)" = $newsec ] || run $B/partx -u --nr $num $dk
    [ "$(cat /sys/class/block/$b/size)" = $newsec ] || fail "the kernel still sees the old size (restart, then Fill)"
    say "ok $((newsec / 2048)) MiB"
    if [ "$nfs" = keep ]; then
        say "step Growing its filesystem (files kept)"
        case $f in
        ext4) run $B/e2fsck -f -y $d; [ $? -le 1 ] || fail "$pn has errors e2fsck could not fix (the partition is larger; Fill later)"
              run $B/resize2fs $d || fail "resize2fs failed (the partition is larger; Fill later)"
              run $B/e2fsck -f -n $d || fail "$pn does not check clean" ;;
        f2fs) f2fs_grow $d || fail "resize.f2fs failed (the partition is larger; Fill later)" ;;
        esac
        say "ok checked"
    else
        say "step Quick format, $nfs"; fs_format $d $nfs; [ "$pn" = userdata ] && remove_meta_key
    fi
    say "done $pn is $((newsec / 2048)) MiB"
}
op_grow() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Resize $1's filesystem"; guard $d
    f=$(fs_of $d); unmount_dev $d
    case $f in
    ext4|ext3|ext2) say "step Checking"; run $B/e2fsck -fy $d; [ $? -le 1 ] || fail "e2fsck found errors"
                    say "step Growing to fill the partition"; run $B/resize2fs $d || fail "resize2fs failed" ;;
    f2fs) say "step Growing to fill the partition"; f2fs_grow $d || fail "resize.f2fs failed" ;;
    *) fail "${f:-raw data}: nothing to resize" ;;
    esac
    say "done the filesystem fills $1 ($(( $(size_of $d) / 1048576 )) MiB)"
}
op_wipe_part() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Wipe $1"; self_part "$1"; guard $d
    [ "$1" = cache ] && { wipe_cache_keep; say "done /cache wiped, RobustBoot's folder kept"; return; }
    f=$(fs_of $d); unmount_dev $d
    case $f in
    ext4|f2fs|vfat|exfat) say "step Quick format, $f"; mkfs_on $d $f "$1" || fail "mkfs failed (see the log)" ;;
    "") say "step Zeroing (raw data)"; _z=$(size_of $d)   # with its size: past the end dd would report an error
        track $_z $BB dd if=/dev/zero of=$d bs=1048576 count=$_z iflag=count_bytes conv=fsync || fail "write failed"
        echo 3 > /proc/sys/vm/drop_caches; say "step Zeroing (checking)"
        [ "$($BB tr -d '\000' < $d | head -c 1 | wc -c)" = 0 ] || fail "not all zero after writing" ;;
    *) fail "unknown filesystem $f" ;;
    esac
    say "done $1 wiped"
}

op_save_logs() {
    dir=$1; shift; say "title Save logs"; mkdir -p "$dir" || fail "cannot make $dir"
    for w in "$@"; do
        case $w in
        rb) cp /tmp/rb-op.log /tmp/rb-ui.log /tmp/rb-model.err /tmp/recovery.log "$dir/" 2>/dev/null; say "ok RobustBoot" ;;
        kernel) dmesg > "$dir/kernel.txt"; say "ok kernel" ;;
        logcat) logcat -d > "$dir/logcat.txt" 2>/dev/null; say "ok logcat" ;;
        pstore) cp /cache/robustboot/kernel-logs/*.gz "$dir/" 2>/dev/null && say "ok kept kernel logs: $(ls "$dir"/*.txt.gz | wc -l)"
                cp /sys/fs/pstore/* "$dir/" 2>/dev/null && say "ok last boot (pstore)" || say "ok no pstore saved" ;;
        esac
    done
    sync; say "done saved in $dir"
}
op_module() {
    say "title Magisk module $(basename "$1")"
    [ -f "$1/module.prop" ] || fail "not a module: $1"
    case $2 in
    on) rm -f "$1/disable" "$1/remove" ;; off) touch "$1/disable" ;; remove) touch "$1/remove" ;;
    *) fail "unknown $2" ;;
    esac
    sync; say "done $2: takes effect at the next start"
}
op_modules_off() {
    say "title Disable all modules"
    for m in "$1"/*/module.prop; do [ -f "$m" ] && touch "$(dirname "$m")/disable"; done
    sync; say "done all disabled: switch them on again one by one"
}
# a path on a storage (SD card, USB, internal): inside it, or (with a second argument) the storage itself
on_storage() {
    case "$1" in */../*|*/..|*/./*|*/.) return 1 ;; esac
    for _r in $(sed -n 's/^STORAGE_[A-Z]*=//p' /rb/device.env | tr -d '"') $(awk '$2 ~ "^/mnt/rb/[^/]+$" {print $2} $2 ~ "^/mnt/rbos/[^/]+$" {print $2 "/media/0"}' /proc/mounts); do
        case "$1" in "$_r"/?*) return 0 ;; "$_r"|"$_r"/) [ -n "$2" ] && return 0 ;; esac
    done
    return 1
}
op_delete_list() {   # /tmp/rb-delete.list: a folder, then the names in it that go (rb-ui, Select)
    l_=/tmp/rb-delete.now; mv /tmp/rb-delete.list $l_ 2>/dev/null || fail "nothing was chosen"
    IFS= read -r fo < $l_; n_=$(($(wc -l < $l_) - 1)); k_=0
    say "title Delete $n_ items"; [ $n_ -gt 0 ] && [ -d "$fo" ] || fail "nothing was chosen"
    # all are looked at before the first one goes
    tail -n +2 $l_ > $l_.names
    while IFS= read -r x_; do
        case "$x_" in ""|.|..|*/*) fail "not a name: $x_" ;; esac
        on_storage "$fo/$x_" || fail "refused: only files on a storage (SD card, USB, internal) are deleted here"
    done < $l_.names || exit 1
    say "step Deleting"
    while IFS= read -r x_; do
        rm -rf "$fo/$x_" || fail "cannot delete $x_ ($k_ of $n_ deleted)"
        k_=$((k_ + 1))
    done < $l_.names || exit 1
    rm -f $l_ $l_.names; sync; say "done $n_ deleted"
}
op_delete_file() {
    say "title Delete $(basename "$1")"
    on_storage "$1" || fail "refused: only files on a storage (SD card, USB, internal) are deleted here"
    rm -rf "$1" || fail "cannot delete"
    sync; say "done deleted"
}

# unlock-data: /data's metadata encryption opened with the installed Android's own Keymaster (/rb/unlock, docs/UNLOCK.md)
# and mounted at /data, then its files (internal storage, app data) for a user without a screen lock. With one they
# stay encrypted: /tmp/rb-data-locked says so.
other_androids() {   # boot items with an encrypted /data of their own: "<data> <super> <meta> <name>"
    for it in $ITEMS/*/item; do
        [ -f "$it" ] || continue
        u=$(sed -n 's/^uses=//p' $it | tr ',' '\n')
        od=$(echo "$u" | sed -n 's/:data$//p' | head -1); os_=$(echo "$u" | sed -n 's/:sys$//p' | head -1); om=$(echo "$u" | sed -n 's/:meta$//p' | head -1)
        [ -n "$od" ] && [ "$od" != userdata ] && [ -n "$os_" ] && [ -n "$om" ] && echo "$od $os_ $om $(sed -n 's/^name=//p' $it)"
    done
}
# (Android's time service, which that starts for TrustZone, sets the clock to what this Android last knew: ours again after it)
unlock_env() { sh /rb/unlock/rb-unlock-env.sh "$@" > /tmp/rb-unlock.log 2>&1; _ur=$?; sh /system/bin/rb-clock.sh load; cat /tmp/rb-unlock.log >> $LOG; return $_ur; }
unlock_why() { sed -n 's/^rb-unlock-env: //p' /tmp/rb-unlock.log | grep -v '^down$' | tail -1; }
mount_plain_data() {   # device
    [ "$(mnt_of $1)" = /mnt/rb/userdata ] && run umount /mnt/rb/userdata
    mkdir -p /data; run mount -t $(fs_of $1) -o nosuid,nodev,noatime $1 /data
}
open_saved() {   # sets end (what userdata is now)
    # files kept from a deleted system: they open with their kept keys, unless a system uses the partition again
    for sp_ in $(sh /system/bin/rb-saved.sh list); do
        cat $ITEMS/*/item 2>/dev/null | sed -n 's/^uses=//p' | tr ',' '\n' | grep -qx "$sp_:data" && continue
        say "step Opening the files kept in $sp_"
        if on_=$(sh /system/bin/rb-saved.sh open $sp_ 2>>$LOG); then
            say "ok your files from $on_ are open"
            if [ $sp_ = userdata ]; then end="/data is mounted: your files from $on_, a deleted system"; echo "$on_" > /tmp/rb-data-saved
            else grep -v "^$sp_|" /tmp/rb-osdata > /tmp/rb-osdata.n 2>/dev/null; echo "$sp_|||$on_ (deleted)" >> /tmp/rb-osdata.n; mv /tmp/rb-osdata.n /tmp/rb-osdata; fi
        else say "ok note: the files kept in $sp_ do not open: $on_"; fi
    done
}
op_open_saved() {   # only those: no Keymaster, so a system can still start from the menu without a restart first
    say "title Open kept files"; end="nothing is kept"; open_saved; say "done $end"
}
op_unlock_data() {
    say "title Unlock data"
    [ -x /rb/unlock/rb-unlock-env.sh ] || fail "this build has no unlock module"
    bad=""; end="/data is mounted already"
    open_saved
    # a wiped /data that no Android has encrypted yet is mounted as it is
    if ! grep -q " /data " /proc/mounts && ud=$(dev_of userdata) && [ -n "$(fs_of $ud)" ]; then
        say "step Mounting /data: it is not encrypted"
        rm -f /tmp/rb-data-plain
        # used already (an Android has started on it): that system does not encrypt at all. Else it is new
        if mount_plain_data $ud; then
            if [ -e /data/system/packages.xml ]; then end="/data is mounted: the installed system does not encrypt it"; : > /tmp/rb-data-plain
            else end="/data is mounted (new and not encrypted yet)"; fi
        else bad="the new /data does not mount (see the log)"; fi
    elif ! grep -q " /data " /proc/mounts; then
        why=$(k_unlock_ready) || fail "$why"
        [ "$(k_unlock_mode)" = rw ] || { export RB_UNLOCK_RO=1; say "ok read-only on this kernel"; }
        say "step Unlocking with the installed Android's Keymaster"
        # Keymaster has been used in this boot: rb-kexec-boot.sh then starts systems through a restart (/tmp: gone with it)
        echo "unlock-data $(date +%s)" > /tmp/rb-keymaster-used
        if unlock_env mount && grep -q " /data " /proc/mounts; then
            sh /system/bin/rb-saved.sh list | grep -qx userdata && rm -rf /cache/robustboot/open/userdata   # the system there has its own way in
            if [ ! -s /tmp/rb-data-locked ]; then end="/data and its files are unlocked"
            elif grep -q "screen lock" /tmp/rb-data-locked; then end="/data is mounted; files behind Android's screen lock stay encrypted"
            else end="/data is mounted; its files stay encrypted: $(head -1 /tmp/rb-data-locked | cut -d' ' -f2-)"; fi
        else bad="not unlocked: $(unlock_why)"; fi
    fi
    # every other installed Android's data, with its own system's Keymaster stack and its own key: Storage lists it
    other_androids > /tmp/rb-others
    while read -r od os_ om nm <&6; do
        grep -q " /mnt/rbos/$od " /proc/mounts && continue
        [ -n "$bad" ] || say "ok $end"
        say "step Unlocking the data of $nm ($od)"
        echo "unlock-data $(date +%s)" > /tmp/rb-keymaster-used
        d=$(dev_of $od) || continue
        if RB_OS_SYS=$os_ RB_OS_META=$om RB_OS_DATA=$od unlock_env mount && grep -q " /mnt/rbos/$od " /proc/mounts; then
            grep -v "^$od|" /tmp/rb-osdata > /tmp/rb-osdata.n 2>/dev/null; echo "$od|$os_|$om|$nm" >> /tmp/rb-osdata.n; mv /tmp/rb-osdata.n /tmp/rb-osdata
            if [ -s /tmp/rb-data-locked.$od ]; then end="$nm: mounted; $(head -1 /tmp/rb-data-locked.$od | cut -d' ' -f2-)"; else end="$nm: its data and files are unlocked"; fi
        else say "ok $nm: not unlocked ($(unlock_why))"; fi
    done 6< /tmp/rb-others
    [ -z "$bad" ] || fail "$bad"
    say "done $end"
}
# unlock-files: the files of an Android user with a screen lock. The PIN, password or pattern is in /tmp/.rb-cred (written
# by rb-ui, never on a command line or in the log) and is deleted here first of all.
op_unlock_files() {   # [data partition of another Android]
    say "title Unlock files"
    [ -s /tmp/.rb-cred ] || fail "nothing was entered"
    set -- "${1:-userdata}"
    if [ "$1" != userdata ]; then
        l=$(grep "^$1|" /tmp/rb-osdata 2>/dev/null) || { rm -f /tmp/.rb-cred; fail "$1 is not mounted: unlock it first"; }
        export RB_OS_DATA=$1; RB_OS_SYS=$(echo "$l" | cut -d'|' -f2); RB_OS_META=$(echo "$l" | cut -d'|' -f3); export RB_OS_SYS RB_OS_META
    else grep -q " /data " /proc/mounts || { rm -f /tmp/.rb-cred; fail "/data is not mounted: unlock it first"; }; fi
    say "step Checking it with the phone's security chip"
    echo "unlock-files $(date +%s)" > /tmp/rb-keymaster-used
    exec 5< /tmp/.rb-cred; rm -f /tmp/.rb-cred
    sh /rb/unlock/rb-unlock-env.sh unlock-user 0 <&5 > /tmp/rb-unlock.log 2>&1; _ur=$?; exec 5<&-
    sh /system/bin/rb-clock.sh load
    cat /tmp/rb-unlock.log >> $LOG
    [ $_ur = 0 ] || fail "$(sed -n 's/^rb-unlock-env: //p' /tmp/rb-unlock.log | grep -v '^down$' | tail -1)"
    say "done the files are unlocked"
}

# Several files and folders from one folder to another, on the same storage or not (rb-ui, Files):
#   copy-list / move-list [both|replace|skip]   /tmp/rb-copy.list: the folder they are in, the folder they go to, then a name
#                                               a line. For a name that is there already: keep both ("name (2)", the default),
#                                               replace it (only once the new one is complete) or leave it out
#   copy-file / move-file <file or folder> <folder>     one of them, keeping both
like_folder() {   # new things <$1> get the owner, the rights and the label of the folder <$2> they are in: Android's apps cannot
    # open what belongs to root (internal storage). FAT, exFAT and NTFS have none of that
    case "$(fs_at "$2")" in ext4|f2fs) ;; *) return 0 ;; esac
    _lo=$(stat -c %u:%g "$2"); _lm=$(stat -c %a "$2"); _lx=$(getfattr -n security.selinux --only-values "$2" 2>/dev/null | tr -d '\000')
    [ "$_lo" = 0:0 ] && return 0
    $BB chown -R "$_lo" "$1"
    $BB find "$1" -type d -exec chmod "$_lm" {} +
    $BB find "$1" -type f -exec chmod 660 {} +
    [ -z "$_lx" ] || $BB find "$1" -exec setfattr -n security.selinux -v "$_lx" {} + 2>/dev/null
    return 0
}
fs_at() { awk -v m="$(df_mount "$1")" '$2 == m {t = $3} END {print t}' /proc/mounts; }
free_name() {   # folder name: "name (2).ext", the first that is free
    _fb=$2; _fe=""; [ -d "$1/$2" ] || case "$2" in ?*.*) _fb=${2%.*}; _fe=.${2##*.} ;; esac
    _fn=2; while [ -e "$1/$_fb ($_fn)$_fe" ]; do _fn=$((_fn + 1)); done
    echo "$_fb ($_fn)$_fe"
}
copy_tree() {   # from to: with the whole job's progress ($_done and $_need, KiB); can be stopped
    $BB cp -r "$1" "$2" >> $LOG 2>&1 &
    _tp=$!; _tl=-1; _tk=0
    while kill -0 $_tp 2>/dev/null; do
        asked_to_stop && { kill $_tp 2>/dev/null; wait $_tp 2>/dev/null; return 130; }
        sleep 0.3; _tr=$(sed -n 's/^rchar: //p' /proc/$_tp/io 2>/dev/null); _tk=$((${_tr:-0} / 1024))
        _tc=$(( (_done + _tk) * 100 / (_need + 1) )); [ $_tc -gt 100 ] && _tc=100
        [ $_tc = $_tl ] || { _tl=$_tc; echo "step $_verb $_k of $_cnt: $(basename "$1")  $_tc%" >> $ST; }
    done
    wait $_tp
}
op_copy_list() {   # move|"" both|replace|skip
    _mv=$1; _same=${2:-both}; _l=/tmp/rb-copy.now; _verb=Copying; [ -z "$_mv" ] || _verb=Moving
    mv /tmp/rb-copy.list $_l 2>/dev/null || fail "nothing was chosen"
    _sd=$(sed -n 1p $_l); _dd=$(sed -n 2p $_l); tail -n +3 $_l > $_l.names; _cnt=$(wc -l < $_l.names)
    _what="$_cnt items"; [ "$_cnt" = 1 ] && _what=$(cat $_l.names)
    if [ -n "$_mv" ]; then say "title Move $_what"; else say "title Copy $_what"; fi
    case $_same in both|replace|skip) ;; *) fail "not a choice: $_same" ;; esac
    [ "$_cnt" -gt 0 ] || fail "nothing was chosen"
    on_storage "$_dd" root || fail "refused: the destination is not on a storage"
    [ -d "$_dd" ] || fail "no folder $_dd"
    _sd=${_sd%/}; _dd=${_dd%/}
    [ -n "$_mv" ] && [ "$_sd" = "$_dd" ] && fail "they are in this folder already"
    _onedev=""; [ -n "$_mv" ] && [ "$(stat -c %d "$_sd")" = "$(stat -c %d "$_dd")" ] && _onedev=1
    # everything is looked at before the first byte is written
    _need=0; _fat=""; [ "$(fs_at "$_dd")" = vfat ] && _fat=1
    while IFS= read -r _n; do
        case "$_n" in ""|.|..|*/*) fail "not a name: $_n" ;; esac
        on_storage "$_sd/$_n" || fail "refused: only files on a storage (SD card, USB, internal) are copied or moved"
        [ -e "$_sd/$_n" ] || fail "$_n is no longer there"
        case "$_dd/" in "$_sd/$_n"/*) fail "a folder cannot go into itself: $_n" ;; esac
        [ -e "$_dd/$_n" ] && [ $_same = skip ] && continue
        [ -n "$_onedev" ] && continue
        [ -n "$_fat" ] && $BB find "$_sd/$_n" -type f -size +4194303k 2>/dev/null | grep -q . &&
            fail "$_n: the destination is FAT32, which holds no file of 4 GiB or more"
        _need=$((_need + $($BB du -sk "$_sd/$_n" | cut -f1)))
    done < $_l.names || exit 1
    _free=$($BB df -kP "$_dd" | awk 'NR == 2 {print $4}')
    [ $_need -le "${_free:-0}" ] || fail "it needs $((_need / 1024)) MiB; there are $((${_free:-0} / 1024)) MiB free"
    _done=0; _k=0; _left=0; _ok=0
    say "step $_verb"; can_cancel 1
    while IFS= read -r _n <&7; do
        _k=$((_k + 1)); _s="$_sd/$_n"; _t="$_dd/$_n"; _old=""
        if [ -e "$_t" ]; then
            if [ $_same = skip ]; then _left=$((_left + 1)); continue
            elif [ $_same = both ] || [ "$_sd" = "$_dd" ]; then _t="$_dd/$(free_name "$_dd" "$_n")"
            else _old=1; fi
        fi
        if [ -n "$_onedev" ]; then
            if [ -n "$_old" ]; then _o="$_dd/.rb-old.$$"; mv "$_t" "$_o" || fail "cannot replace $_n"; fi
            mv "$_s" "$_t" 2>> $LOG || { [ -z "$_old" ] || mv "$_o" "$_t"; fail "cannot move $_n ($_ok of $_cnt moved)"; }
            [ -z "$_old" ] || rm -rf "${_o:?}"
            _ok=$((_ok + 1)); continue
        fi
        # under another name until it is complete: what is there is never half overwritten
        _p="$_dd/.rb-new.$$"; rm -rf "${_p:?}"
        copy_tree "$_s" "$_p" || { rm -rf "${_p:?}"; asked_to_stop && fail "Cancelled: $_ok of $_cnt done, the unfinished one was removed."; fail "cannot copy $_n (see the log); $_ok of $_cnt done"; }
        [ "$(tree_sum "$_s")" = "$(tree_sum "$_p")" ] || { rm -rf "${_p:?}"; fail "the copy of $_n is not complete; $_ok of $_cnt done"; }
        like_folder "$_p" "$_dd"
        [ -z "$_old" ] || rm -rf "${_t:?}"
        mv "$_p" "$_t" || fail "cannot name the copy of $_n"
        _done=$((_done + $($BB du -sk "$_s" | cut -f1)))
        if [ -n "$_mv" ]; then sync; rm -rf "${_s:?}" || fail "$_n was copied, but the original could not be removed"; fi
        _ok=$((_ok + 1))
    done 7< $_l.names || exit 1
    can_cancel 0; say "step Writing the rest to the storage"; sync; rm -f $_l $_l.names
    _w=copied; [ -z "$_mv" ] || _w=moved
    if [ $_left -gt 0 ]; then say "done $_ok $_w, $_left left out (already there)"; else say "done $_what $_w"; fi
}
tree_sum() { $BB find "$1" -type f -exec stat -c %s {} + 2>/dev/null | awk '{n++; s += $1} END {printf "%d %.0f\n", n, s}'; }
op_copy_file() { printf '%s\n%s\n%s\n' "$(dirname "${1%/}")" "$2" "$(basename "$1")" > /tmp/rb-copy.list; op_copy_list "$3" both; }
op_rename_item() {   # id new-name: the name the boot menu shows
    say "title Rename a system"
    need_cache
    f=$ITEMS/$1/item
    case "$1" in ""|*/*|.|..) fail "not a system id: $1" ;; esac
    [ -f "$f" ] || fail "no system $1"
    _n=$(printf '%s' "$2" | tr -d '\000-\037' | cut -c1-40)
    [ -n "$_n" ] || fail "an empty name"
    awk -v n="$_n" 'BEGIN {done = 0} /^name=/ {print "name=" n; done = 1; next} {print} END {if (!done) print "name=" n}' $f > $f.new &&
        mv $f.new $f || fail "cannot write $f"
    sync; say "done named $_n"
}
op_rename_file() {   # path new-name
    _s=${1%/}; _n=$2
    say "title Rename $(basename "$_s")"
    on_storage "$_s" || fail "refused: only files on a storage (SD card, USB, internal) are renamed"
    case "$_n" in ""|.|..|*/*) fail "not a name: $_n" ;; esac
    [ -e "$_s" ] || fail "$(basename "$_s") is no longer there"
    [ -e "$(dirname "$_s")/$_n" ] && fail "$_n is already there"
    run mv "$_s" "$(dirname "$_s")/$_n" || fail "cannot rename (see the log)"
    sync; say "done renamed to $_n"
}

cmd=$1; shift
# One operation at a time: two installs share /tmp/rb-zitem, the plan file and the partition table (santoni,
# 2026-12-16: a second install cleared the first one's folder as it stored its boot item). A second one is refused
# without touching the first one's status; a lock left by a killed run is taken over.
case $cmd in
mount|mount-storage) ;;
*)  # the lock: a link naming this process (making a link fails when one exists; mkdir here does not)
    [ -d /tmp/rb-op.lock ] && [ ! -L /tmp/rb-op.lock ] && rm -rf /tmp/rb-op.lock   # an older build's lock folder
    if ! ln -s $$ /tmp/rb-op.lock 2>/dev/null; then
        lp=$(readlink /tmp/rb-op.lock 2>/dev/null)
        if [ -n "$lp" ] && kill -0 "$lp" 2>/dev/null; then
            echo "rb-do: another operation is running (pid $lp): $cmd refused" >&2
            echo "[$(date +%T)] REFUSED $cmd: another operation is running (pid $lp)" >> $LOG
            exit 75
        fi
        rm -rf /tmp/rb-op.lock; ln -s $$ /tmp/rb-op.lock || exit 75
    fi
    # the kernel write guard again at the end: a table change makes new partition devices, writable
    rs_parts=""; STILL=""; trap 'bk_go; links_back; restore_open; unlock_parts; super_back; [ -f /tmp/rb-lent ] && { _l=$(tail -1 $ST); boot_back; echo "$_l" >> $ST; }; sh /system/bin/rb-part-class.sh --apply >> $LOG 2>&1; rm -f /tmp/rb-op.lock /tmp/rb-op.lock.plan; sh /system/bin/rb-cores.sh low' EXIT
    sh /system/bin/rb-cores.sh work ;;
esac
# a plan is read more than once during an operation: it is read from a private copy, so a plan written meanwhile
# (the screen, for the next one) cannot change this one halfway
case $cmd in
partition|install-item|install-zip|install-sysimg)
    [ -r "$1" ] && cp "$1" /tmp/rb-op.lock.plan && set -- /tmp/rb-op.lock.plan ;;
esac
[ "$cmd" = mount ] || [ "$cmd" = mount-storage ] || rm -f $CX
: > $ST; echo "== rb-do $cmd $* ($(date))" >> $LOG
# Is this RobustBoot on the phone it was built for? Phones of one family share a kernel and a ROM, and report the
# same product names (the unified Mi8937 ROM says Mi8937_4_19 on all of them), so device.env names a compatible
# string of this phone's device tree. A RobustBoot on another phone, or a profile not yet confirmed on a real phone
# (DEVICE_STATUS=unverified), changes no partition table and writes no identity partition, and does not put
# RobustBoot into boot. On another phone nothing writes a partition; on an unverified one, ordinary writes to
# partitions the rules know (guard: rb-part-class.sh) are allowed, as TWRP allows them to its fstab's partitions.
_dtc=$(sed -n 's/^DEVICE_DT_COMPATIBLE=//p' /rb/device.env 2>/dev/null | tr -d '"')
_dst=$(sed -n 's/^DEVICE_STATUS=//p' /rb/device.env 2>/dev/null | tr -d '"')
_why=""
if [ -n "$_dtc" ] && [ -r /proc/device-tree/compatible ] &&
   ! tr '\000' '\n' < /proc/device-tree/compatible | grep -qx "$_dtc"; then
    _why="this RobustBoot is built for $(sed -n 's/^DEVICE_NAME=//p' /rb/device.env | tr -d '"'), not this phone ($(tr '\000' ' ' < /proc/device-tree/compatible))"
    _why_all=1
elif [ "$_dst" = unverified ]; then
    _why="this phone's profile is not confirmed on a real phone yet"
fi
if [ -n "$_why" ]; then
    case $cmd in
    mount|mount-storage|unmount|save-logs|unlock-data|open-saved|unlock-files|backup|copy-file|move-file|copy-list|move-list|rename-file|delete-file|delete-list|can-write|usb-drive|fastbootd) ;;
    # unverified: writes inside known partitions (each checked by guard); no table changes, no RobustBoot in boot
    flash|format|wipe|restore|install|repair|grow|wipe-part) [ -n "$_why_all" ] && fail "refused: $_why: RobustBoot writes no partition on it" ;;
    *) [ -n "$_why_all" ] && fail "refused: $_why: RobustBoot writes no partition on it"
       fail "refused: $_why: partition table changes, systems and RobustBoot in boot wait until it is confirmed" ;;
    esac
fi
case $cmd in
flash)   [ $# = 2 ] || fail "usage: flash <image> <partition>"; op_flash "$@" ;;
format)  [ $# -ge 2 ] || fail "usage: format <partition> <fs> [label]"; op_format "$@" ;;
wipe)    case $1 in cache) op_wipe_cache ;; data) op_factory_reset ;; everything) op_wipe_data ;; dalvik) op_wipe_dalvik ;; *) fail "wipe cache, data or dalvik" ;; esac ;;
backup)  [ $# -ge 2 ] || fail "usage: backup <folder> <partition>..."; op_backup "$@" ;;
restore) [ $# -ge 2 ] || fail "usage: restore <folder> <partition>..."; op_restore "$@" ;;
copy-file) [ $# = 2 ] || fail "usage: copy-file <file or folder> <folder>"; op_copy_file "$1" "$2" ;;
copy-list) op_copy_list "" "$1" ;;
move-list) op_copy_list move "$1" ;;
move-file) [ $# = 2 ] || fail "usage: move-file <file or folder> <folder>"; op_copy_file "$1" "$2" move ;;
unlock-data) op_unlock_data ;;
open-saved) op_open_saved ;;
unlock-files) op_unlock_files "$1" ;;
sideload) op_sideload "$1" ;;
wipe-list) [ $# -ge 1 ] || fail "nothing chosen"; op_wipe_list "$@" ;;
rename-item) [ $# = 2 ] || fail "usage: rename-item <id> <name>"; op_rename_item "$1" "$2" ;;
rename-file) [ $# = 2 ] || fail "usage: rename-file <path> <new name>"; op_rename_file "$1" "$2" ;;
install) [ $# = 1 ] || fail "usage: install <zip>"; op_install "$1" ;;
rb-install-boot) op_rb_install_boot ;;
rb-install-recovery) op_rb_install_recovery ;;
rb-update-boot) op_rb_update_boot ;;
delete-snapshot) op_delete_snapshot "$1" ;;
partition) [ $# = 1 ] || fail "usage: partition <plan file>"; op_partition "$1" ;;
part-delete) [ $# = 1 ] || fail "usage: part-delete <name>"; op_part_delete "$1" ;;
install-item) [ $# = 1 ] || fail "usage: install-item <plan file>"; op_install_item "$1" ;;
install-zip) [ $# = 1 ] || fail "usage: install-zip <plan file>"; op_install_zip "$1" ;;
mount) op_mount "$1" ;;
mount-storage) op_mount_storage "$1" ;;
usb-drive) op_usb_drive "$1" ;;
fastbootd) op_fastbootd "$1" ;;
lp) [ $# -ge 2 ] || fail "usage: lp create|resize|delete|flash|new ..."; op_lp "$@" ;;
unmount) op_unmount "$1" ;;
repair) op_repair "$1" ;;
grow) op_grow "$1" ;;
resize-part) [ $# = 3 ] || fail "usage: resize-part <partition> <bytes> <keep|filesystem>"; op_resize_part "$@" ;;
wipe-part) op_wipe_part "$1" ;;
save-logs) op_save_logs "$@" ;;
module) op_module "$1" "$2" ;;
modules-off) op_modules_off "$1" ;;
delete-file) op_delete_file "$1" ;;
delete-list) op_delete_list ;;
rb-uninstall-boot) op_rb_uninstall_boot "$1" ;;
install-sysimg) [ $# = 1 ] || fail "usage: install-sysimg <plan>"; op_install_sysimg "$1" ;;
delete-item) [ $# -ge 1 ] || fail "usage: delete-item <id> [free]"; op_delete_item "$@" ;;
can-write) d=$(dev_of "$1") || fail "no partition $1"; guard $d; say "done allowed: $1 ($d)" ;;
*) fail "unknown command $cmd" ;;
esac
