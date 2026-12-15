#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here, so any size over 2 GiB came out wrong
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# RobustBoot's actions: everything that writes. rb-ui runs one command at a time and shows its progress.
#   rb-do.sh flash   <image file> <partition>          write a raw image, then read it back and compare sha256
#   rb-do.sh format  <partition|/dev/block/X> <ext4|f2fs|vfat|exfat> [label]
#   rb-do.sh wipe    <cache|data>                     cache: format, keeping /cache/robustboot; data: factory reset
#   rb-do.sh backup  <folder> <partition>...           raw images + SHA256SUMS, each read back and checked
#   rb-do.sh restore <folder> <partition>...           checks the files first, writes, reads back
#   rb-do.sh install <zip>                             runs the zip's own installer (update-binary), like TWRP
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
# install reads: RB_KEEP_BOOT (1), RB_KEEP_RECOVERY (setting keep_recovery, 1), RB_WIPE_CACHE (0), RB_REBOOT (0)
# Partitions are named as in /dev/block/by-name (GPT names). Progress goes to /tmp/rb-op.status, one line each:
#   title <what>  |  step <what is being done>  |  ok <step done, details>  |  fail <why>  |  done <summary>
# Everything a tool prints goes to /tmp/rb-op.log.
#
# The write guard (device's partitions.conf, copied to /rb/partitions.conf):
#   protected  never written, by any command
#   identity   written only by restore, from this phone's own backup (RB_IDENTITY_OK=1 set by restore itself)
#   whole disks are never written here (partitioning has its own commands, which keep protected partitions in place)
B=/rb/bin
BB=$B/busybox
ST=/tmp/rb-op.status
LOG=/tmp/rb-op.log
PCONF=/rb/partitions.conf
BYNAME=$(sed -n 's/^BYNAME=//p' /rb/device.env 2>/dev/null)
BYNAME=${BYNAME:-/dev/block/by-name}
export MKE2FS_CONFIG=/rb/etc/mke2fs.conf

# The log is shown live on the Operation screen: each step and result goes there too, with the time
say() {
    l="$*"; echo "$l" >> $ST
    case $1 in
    title) echo "[$(date +%T)] == ${l#* }" ;;
    step) STEP=${l#* }; echo "[$(date +%T)] -> $STEP" ;;
    ok) echo "[$(date +%T)]    ok ${l#* }" ;;
    done) echo "[$(date +%T)] DONE ${l#* }" ;;
    esac >> $LOG
}
fail() { echo "fail $*" >> $ST; echo "[$(date +%T)] FAIL $*" >> $LOG; exit 1; }
run() { echo "[$(date +%T)] + $*" >> $LOG; "$@" >> $LOG 2>&1; }
# dd that shows how far it is: the step gets "  45%" and the log a line, every 2 s. Measured by the bytes dd has
# read (/proc/<pid>/io rchar), against the size of if=.
copy() {   # its variables are _c*: callers keep theirs (b, r, a ...)
    _csrc=""; for _ca in "$@"; do case $_ca in if=*) _csrc=${_ca#if=} ;; esac; done
    if [ -b "$_csrc" ]; then _ctotal=$(size_of "$_csrc"); else _ctotal=$(stat -c %s "$_csrc" 2>/dev/null); fi
    echo "[$(date +%T)] + dd $*" >> $LOG
    dd "$@" >> $LOG 2>&1 &
    _cpid=$!; _cbase=$STEP; _clast=-1
    while kill -0 $_cpid 2>/dev/null; do
        sleep 2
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
dev_of() {   # a by-name partition or a /dev/block path -> the block device
    case "$1" in /dev/*) d=$1 ;; *) d=$BYNAME/$1 ;; esac
    [ -e "$d" ] || return 1
    $B/busybox readlink -f "$d"
}
name_of() {  # block device -> its GPT name (empty for a whole disk or an unnamed partition)
    sed -n 's/^PARTNAME=//p' /sys/class/block/$(basename "$1")/uevent 2>/dev/null
}
class_of() { # GPT name -> protected / identity / other
    [ -n "$1" ] || { echo other; return; }
    for c in protected identity; do
        grep -E "^$c[[:space:]]" $PCONF | tr ' \t' '\n\n' | grep -qx "$1" && { echo $c; return; }
    done
    echo other
}
guard() {    # may this command write this device?
    d=$1
    [ -e /sys/class/block/$(basename $d)/partition ] || fail "refused: $d is a whole disk"
    n=$(name_of $d)
    case $(class_of "$n") in
    protected) fail "refused: $n is protected (bootloader / TrustZone): RobustBoot never writes it" ;;
    identity) [ "$RB_IDENTITY_OK" = 1 ] || fail "refused: $n holds this phone's identity; only a restore of its own backup writes it" ;;
    esac
    return 0
}
size_of() { $B/busybox blockdev --getsize64 "$1"; }
fs_of() { $B/blkid -o value -s TYPE "$1" 2>/dev/null; }
unmount_dev() {   # unmount everything on this device (also through a dm device on top of it)
    for m in $(awk -v d="$1" '$1==d {print $2}' /proc/mounts | sort -r); do run umount "$m" || run umount -l "$m"; done
    for h in /sys/class/block/$(basename $1)/holders/*; do
        [ -e "$h" ] || continue
        hd=/dev/block/$(basename $h)
        for m in $(awk -v d="$hd" '$1==d {print $2}' /proc/mounts | sort -r); do run umount "$m" || run umount -l "$m"; done
    done
}
sha_of_dev() { head -c "$2" "$1" | sha256sum | cut -d' ' -f1; }

# ---- commands ----
op_flash() {
    f=$1; p=$2
    say "title Flash $(basename "$f") to $p"
    [ -r "$f" ] || fail "cannot read $f"
    d=$(dev_of "$p") || fail "no partition $p"
    guard $d
    sz=$(stat -c %s "$f"); psz=$(size_of $d)
    [ "$sz" -le "$psz" ] || fail "$(basename "$f") is $sz bytes, $p only $psz"
    [ "$($B/busybox od -An -tx4 -N4 "$f" | tr -d ' ')" = "ed26ff3a" ] && fail "a sparse image: unpack it first (simg2img)"
    say "step Checking the file"
    want=$(sha256sum "$f" | cut -d' ' -f1)
    say "ok checked sha256 ${want%${want#????????????}}"
    unmount_dev $d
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

mkfs_on() {   # device fs [label]
    d=$1; fs=$2; l=$3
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
op_format() {
    p=$1; fs=$2; l=$3
    say "title Format $p as $fs"
    d=$(dev_of "$p") || fail "no partition $p"
    guard $d
    [ "$(class_of "$(name_of $d)")" = identity ] && fail "refused: identity partitions are never formatted"
    unmount_dev $d
    say "step Making the filesystem"
    mkfs_on $d $fs "$l" || fail "mkfs failed (see the log)"
    say "ok $fs on $(basename $d), $(( $(size_of $d) / 1048576 )) MiB"
    say "step Checking it mounts"
    check_mount $d $fs || fail "the new filesystem does not mount"
    say "ok mounts, a file written and read back"
    say "done $p is an empty $fs filesystem"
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

op_wipe_data() {   # factory reset: userdata emptied, its metadata encryption key removed (a new one is made at boot)
    say "title Factory reset"
    d=$(dev_of userdata) || fail "no userdata partition"
    guard $d
    md=$(dev_of oem)   # /metadata on this layout is a named partition; the key folder is deleted, the partition kept
    unmount_dev $d
    say "step Formatting userdata"
    mkfs_on $d f2fs-android || fail "mkfs failed"
    say "ok f2fs (Android profile: encryption, quotas)"
    if [ -n "$md" ]; then
        say "step Removing its encryption key"
        mm=/tmp/rb-meta.$$; mkdir -p $mm
        if grep -q " /metadata " /proc/mounts; then mm=/metadata; else run mount -t ext4 $md $mm || fail "cannot mount /metadata"; fi
        run rm -rf $mm/vold/metadata_encryption $mm/vold/checkpoint
        [ "$mm" = /metadata ] || { run umount $mm; rmdir $mm; }
        say "ok a new key is made at the next Android start"
    fi
    say "step Wiping cache"; wipe_cache_keep; say "ok cache (RobustBoot's folder kept)"
    say "done data wiped: Android starts with its setup"
}

op_backup() {
    dir=$1; shift
    say "title Back up $# partitions"
    mkdir -p "$dir" || fail "cannot make $dir"
    need=0; for p in "$@"; do d=$(dev_of "$p") || fail "no partition $p"; need=$((need + $(size_of $d))); done
    free=$(( $($BB df -k "$dir" | awk 'NR==2 {print $4}') * 1024 ))
    [ $need -lt $free ] || { rmdir "$dir" 2>/dev/null; fail "not enough space: $((need / 1048576)) MiB needed, $((free / 1048576)) MiB free"; }
    sums=$dir/SHA256SUMS
    for p in "$@"; do
        d=$(dev_of "$p") || fail "no partition $p"
        say "step $p"
        copy if=$d of="$dir/$p.img" bs=1048576 || fail "read of $p failed"
        h=$(sha256sum "$dir/$p.img" | cut -d' ' -f1)
        [ "$(sha_of_dev $d $(stat -c %s "$dir/$p.img"))" = "$h" ] || fail "$p changed while it was read"
        grep -v "  $p.img\$" "$sums" > "$sums.new" 2>/dev/null; echo "$h  $p.img" >> "$sums.new"; mv "$sums.new" "$sums"
        say "ok $p $(( $(stat -c %s "$dir/$p.img") / 1048576 )) MiB, sha256 ${h%${h#????????????}}"
    done
    sync
    say "done $# partitions in $dir"
}

op_restore() {
    dir=$1; shift
    if [ $# = 0 ]; then   # every ordinary partition in it (identity ones are restored only by name, from Advanced)
        [ -f "$dir/SHA256SUMS" ] || fail "no SHA256SUMS in $dir"
        set -- $(for f in $(awk '{print $2}' "$dir/SHA256SUMS"); do p=${f%.img}
                 [ "$(class_of $p)" = other ] && dev_of $p >/dev/null && echo $p; done)
        [ $# -gt 0 ] || fail "nothing to restore in $dir"
    fi
    say "title Restore $# partitions"
    [ -f "$dir/SHA256SUMS" ] || fail "no SHA256SUMS in $dir"
    say "step Checking the backup files"
    keep=""
    for p in "$@"; do grep -q "  $p.img\$" "$dir/SHA256SUMS" && keep="$keep $p" || say "ok $p is not in this backup: skipped"; done
    set -- $keep
    [ $# -gt 0 ] || fail "none of them is in this backup"
    for p in "$@"; do
        want=$(awk -v f="$p.img" '$2==f {print $1}' "$dir/SHA256SUMS")
        [ "$(sha256sum "$dir/$p.img" | cut -d' ' -f1)" = "$want" ] || fail "$p.img does not match its sha256"
    done
    say "ok all $# files match"
    for p in "$@"; do
        d=$(dev_of "$p") || fail "no partition $p"
        RB_IDENTITY_OK=1 guard $d    # a restore of the phone's own backup may write identity partitions
        sz=$(stat -c %s "$dir/$p.img")
        [ "$sz" -le "$(size_of $d)" ] || fail "$p.img is bigger than the partition"
        unmount_dev $d
        say "step $p"
        copy if="$dir/$p.img" of=$d bs=1048576 conv=fsync || fail "write of $p failed"
        echo 3 > /proc/sys/vm/drop_caches
        [ "$(sha_of_dev $d $sz)" = "$(awk -v f="$p.img" '$2==f {print $1}' "$dir/SHA256SUMS")" ] || fail "$p reads back differently"
        say "ok $p written and read back"
    done
    say "done $# partitions restored"
}

op_install() {   # the zip's installer, run as TWRP runs it: update-binary <api 3> <fd for its messages> <zip>
    z=$1
    say "title Install $(basename "$z")"
    [ -r "$z" ] || fail "cannot read $z"
    w=/tmp/rb-install; rm -rf $w; mkdir -p $w
    say "step Reading the installer"
    $B/busybox unzip -p "$z" META-INF/com/google/android/update-binary > $w/update-binary 2>>$LOG
    [ -s $w/update-binary ] || fail "not an installer zip (no update-binary)"
    chmod 755 $w/update-binary
    say "ok update-binary, $(( $(stat -c %s $w/update-binary) / 1024 )) KiB"
    b=$(dev_of boot); rm -f /tmp/rb-keep-boot.img /tmp/rb-keep-recovery.img
    [ "${RB_KEEP_BOOT:-1}" = 1 ] && is_rb_boot $b && head -c $(img_bytes $b) $b > /tmp/rb-keep-boot.img
    kr=${RB_KEEP_RECOVERY:-$(get_setting keep_recovery)}
    r=$(dev_of recovery) && [ "${kr:-1}" = 1 ] && [ "$(img_cmdline $r)" = "$(cat /rb/own-cmdline.txt)" ] &&
        head -c $(img_bytes $r) $r > /tmp/rb-keep-recovery.img
    say "step Running it"
    mkfifo $w/pipe
    ( while read -r cmd arg; do
          case $cmd in ui_print) [ -n "$arg" ] && say "ok $arg" ;; esac
          echo "updater: $cmd $arg" >> $LOG
      done < $w/pipe ) &
    reader=$!
    ( cd $w && ./update-binary 3 3 "$z" 3>$w/pipe >> $LOG 2>&1 ); r=$?
    wait $reader
    [ $r = 0 ] || fail "the installer stopped with error $r (see the log)"
    sync
    if [ -f /tmp/rb-keep-boot.img ]; then   # the zip wrote its boot image over RobustBoot: move it into the boot item
        b=$(dev_of boot)
        if ! is_rb_boot $b; then
            say "step Keeping RobustBoot in boot"
            id=$(get_setting boot_default); d=$ITEMS/$id
            [ -n "$id" ] && mkdir -p $d && head -c $(img_bytes $b) $b > $d/boot.img || fail "cannot keep the new boot image"
            h=$(sha256sum $d/boot.img | cut -d' ' -f1)
            sed -i "s/^sha256=.*/sha256=$h/; s/^kernel=.*/kernel=$(kver_of $d/boot.img)/" $d/item
            write_verify /tmp/rb-keep-boot.img $b
            say "ok the zip's boot image is now $id's; RobustBoot stays in boot"
        fi
        rm -f /tmp/rb-keep-boot.img
    fi
    if [ -f /tmp/rb-keep-recovery.img ]; then   # the zip wrote its own recovery: RobustBoot goes back
        r=$(dev_of recovery)
        if [ "$(img_cmdline $r)" != "$(cat /rb/own-cmdline.txt)" ]; then
            say "step Keeping RobustBoot as recovery"
            write_verify /tmp/rb-keep-recovery.img $r
            say "ok the zip's recovery was replaced by RobustBoot again"
        fi
        rm -f /tmp/rb-keep-recovery.img
    fi
    [ "$RB_WIPE_CACHE" = 1 ] && { say "step Wiping caches"; wipe_cache_keep; rm -rf /data/dalvik-cache 2>/dev/null; say "ok /cache and the ART cache"; }
    if [ "$RB_REBOOT" = 1 ]; then say "done installed: restarting in 3 s"; sync; sleep 3; setprop sys.powerctl reboot,; exit 0; fi
    say "done installed"
}

# ---- RobustBoot in the boot partition ----
ITEMS=/cache/robustboot/items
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
    head -c $n $r > /tmp/rb-self.img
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
    [ "$($BB dd if=$b bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "boot holds no boot image: nothing to keep"
    say "step Keeping what boot holds as a boot item"
    os=$(get_setting os_name); os=${os:-Android}
    id=$(echo "$os" | tr 'A-Z' 'a-z' | sed 's/[^a-z0-9]\{1,\}/-/g; s/^-//; s/-$//' | cut -c1-20); id=${id:-os}
    d=$ITEMS/$id; mkdir -p $d
    head -c $(img_bytes $b) $b > $d/boot.img || fail "cannot copy boot"
    h=$(sha256sum $d/boot.img | cut -d' ' -f1)
    [ "$(sha_of_dev $b $(stat -c %s $d/boot.img))" = "$h" ] || fail "the copy differs from boot"
    { echo "name=$os"; echo "kind=android"; echo "kernel=$(kver_of $d/boot.img)"
      echo "where=Internal eMMC (its own partitions)"; echo "uses=$(sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"')"
      echo "sha256=$h"; } > $d/item
    set_setting boot_default $id
    sync
    say "ok $os kept: $(( $(stat -c %s $d/boot.img) / 1048576 )) MiB, sha256 ${h%${h#????????????}}"
    say "step Preparing RobustBoot's image"
    rb_self_image
    [ "$(stat -c %s /tmp/rb-self.img)" -le "$(size_of $b)" ] || fail "RobustBoot is bigger than boot: nothing written"
    say "ok from the recovery partition, marked for boot"
    say "step Writing boot"
    write_verify /tmp/rb-self.img $b
    say "ok written and read back"
    say "done RobustBoot is in boot: at power-up it starts $os (or shows the menu)"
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
    head -c $(img_bytes $b) $b > /tmp/rb-rec.img
    img_set_cmdline /tmp/rb-rec.img "$(cat /rb/own-cmdline.txt)"
    [ "$(img_bytes /tmp/rb-rec.img)" -le "$(size_of $r)" ] || fail "the image is bigger than recovery"
    say "ok RobustBoot from boot, without the boot marker"
    say "step Writing recovery"
    write_verify /tmp/rb-rec.img $r
    say "ok written and read back"
    say "done RobustBoot is the recovery too (Volume Up + Power)"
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

mnt_of() { awk -v d="$1" '$1==d {print $2; exit}' /proc/mounts; }
op_mount() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Mount $1"
    [ -n "$(mnt_of $d)" ] && { say "done already mounted at $(mnt_of $d)"; return; }
    f=$(fs_of $d); [ -n "$f" ] || fail "$1 holds no filesystem"
    mp=$(awk -v n="/$1" '$2==n {print $2; exit}' /etc/fstab /etc/recovery.fstab 2>/dev/null); mp=${mp:-/mnt/rb/$1}
    mkdir -p $mp; run mount -t $f $d $mp || fail "mount failed (see the log)"
    say "done mounted at $mp"
}
op_unmount() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Unmount $1"
    unmount_dev $d; [ -z "$(mnt_of $d)" ] || fail "still in use"
    say "done unmounted"
}
op_repair() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Repair $1"; guard $d
    f=$(fs_of $d); unmount_dev $d
    say "step Checking its $f filesystem"
    case $f in
    ext4|ext3|ext2) run $B/e2fsck -fy $d; r=$?; [ $r -le 1 ] || fail "e2fsck: errors left (code $r)" ;;
    f2fs)  run $B/fsck.f2fs -f -y $d || fail "fsck.f2fs failed" ;;
    vfat)  run $B/fsck.fat -a $d || fail "fsck.fat failed" ;;
    exfat) run $B/fsck.exfat -y $d || fail "fsck.exfat failed" ;;
    *) fail "no repair tool for ${f:-raw data}" ;;
    esac
    say "done $1 checked and repaired"
}
op_grow() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Resize $1's filesystem"; guard $d
    f=$(fs_of $d); unmount_dev $d
    case $f in
    ext4|ext3|ext2) say "step Checking"; run $B/e2fsck -fy $d; [ $? -le 1 ] || fail "e2fsck found errors"
                    say "step Growing to fill the partition"; run $B/resize2fs $d || fail "resize2fs failed" ;;
    f2fs) command -v resize.f2fs >/dev/null || fail "resize.f2fs is not in this image"
          run resize.f2fs $d || fail "resize.f2fs failed" ;;
    *) fail "${f:-raw data}: nothing to resize" ;;
    esac
    say "done the filesystem fills $1 ($(( $(size_of $d) / 1048576 )) MiB)"
}
op_wipe_part() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Wipe $1"; guard $d
    [ "$1" = cache ] && { wipe_cache_keep; say "done /cache wiped, RobustBoot's folder kept"; return; }
    f=$(fs_of $d); unmount_dev $d
    case $f in
    ext4|f2fs|vfat|exfat) say "step Quick format, $f"; mkfs_on $d $f "$1" || fail "mkfs failed (see the log)" ;;
    "") [ $(size_of $d) -le 67108864 ] || fail "raw partitions over 64 MiB are not zeroed here"
        say "step Zeroing (raw data)"; run dd if=/dev/zero of=$d bs=1048576 conv=fsync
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
        pstore) cp /sys/fs/pstore/* "$dir/" 2>/dev/null && say "ok last boot (pstore)" || say "ok no pstore saved" ;;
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
op_delete_file() {
    say "title Delete $(basename "$1")"
    ok=0
    for r in $(sed -n 's/^STORAGE_[A-Z]*=//p' /rb/device.env | tr -d '"'); do
        case "$1" in "$r"/?*) ok=1 ;; esac
    done
    [ $ok = 1 ] || fail "refused: only files on a storage (SD card, USB, internal) are deleted here"
    case "$1" in */../*|*/..) fail "refused: .. in the path" ;; esac
    rm -rf "$1" || fail "cannot delete"
    sync; say "done deleted"
}

cmd=$1; shift
: > $ST; echo "== rb-do $cmd $* ($(date))" >> $LOG
case $cmd in
flash)   [ $# = 2 ] || fail "usage: flash <image> <partition>"; op_flash "$@" ;;
format)  [ $# -ge 2 ] || fail "usage: format <partition> <fs> [label]"; op_format "$@" ;;
wipe)    case $1 in cache) op_wipe_cache ;; data) op_wipe_data ;; dalvik) op_wipe_dalvik ;; *) fail "wipe cache, data or dalvik" ;; esac ;;
backup)  [ $# -ge 2 ] || fail "usage: backup <folder> <partition>..."; op_backup "$@" ;;
restore) [ $# -ge 2 ] || fail "usage: restore <folder> <partition>..."; op_restore "$@" ;;
install) [ $# = 1 ] || fail "usage: install <zip>"; op_install "$1" ;;
rb-install-boot) op_rb_install_boot ;;
rb-install-recovery) op_rb_install_recovery ;;
rb-update-boot) op_rb_update_boot ;;
delete-snapshot) op_delete_snapshot "$1" ;;
mount) op_mount "$1" ;;
unmount) op_unmount "$1" ;;
repair) op_repair "$1" ;;
grow) op_grow "$1" ;;
wipe-part) op_wipe_part "$1" ;;
save-logs) op_save_logs "$@" ;;
module) op_module "$1" "$2" ;;
modules-off) op_modules_off "$1" ;;
delete-file) op_delete_file "$1" ;;
rb-uninstall-boot) op_rb_uninstall_boot "$1" ;;
can-write) d=$(dev_of "$1") || fail "no partition $1"; guard $d; say "done allowed: $1 ($d)" ;;
*) fail "unknown command $cmd" ;;
esac
