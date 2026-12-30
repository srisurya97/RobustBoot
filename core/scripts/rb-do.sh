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
#   rb-do.sh install-add <zip> <item>                 an addition (Google apps) for an Android in partitions of its own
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
#   rb-do.sh addon-add <zip> <place> | addon <folder> on|off|remove    plugins of RobustBoot itself (docs/design/ADDONS.md)
#   rb-do.sh extract <archive> | zip <file or folder> | checksum <file>     on a storage, beside the original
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
fs_on() {   # the mounts of a device, in one line, also those of a device-mapper device on top of it (an unlocked /data)
    _fo=$(mounts_of "$1"); for _fh in /sys/class/block/$(basename "$1")/holders/*; do [ -e "$_fh" ] && _fo="$_fo $(mounts_of /dev/block/${_fh##*/})"; done
    echo $_fo
}
# /sdcard: the internal storage, mounted there while /data is (a bind mount, as Android has it), over the empty read-only
# file system of rb-init.sh. Before a system has made its folder, /data itself, as rb-ui shows it. Called around every operation.
sdcard_src() { _si=$(sed -n 's/^STORAGE_INTERNAL=//p' /rb/device.env 2>/dev/null | tr -d '"'); [ -d "$_si" ] || _si=/data; }
sdcard_follow() {
    [ -d /sdcard ] && [ ! -L /sdcard ] || return 0
    sdcard_src; _sm=$(awk -v r="${_si#/data}" '$5 == "/data" {d = $3} END {if (d) print d, (r ? r : "/")}' /proc/self/mountinfo)
    [ "$(awk '$5 == "/sdcard" {d = $3 " " $4} END {print d}' /proc/self/mountinfo)" = "${_sm:--}" ] && return 0
    while [ "$(grep -c ' /sdcard ' /proc/mounts)" -gt 1 ]; do $BB umount /sdcard 2>/dev/null || $BB umount -l /sdcard || break; done
    grep -q ' /sdcard ' /proc/mounts || $BB mount -t tmpfs -o ro,mode=0755 tmpfs /sdcard
    [ -z "$_sm" ] || $BB mount -o bind "$_si" /sdcard || echo "/sdcard: cannot mount $_si there" >> $LOG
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

# The operations, by topic (rb-do.d/<topic>.sh; they share the helpers above and each other's)
. /system/bin/rb-img.sh || { fail "RobustBoot is damaged: rb-img.sh is missing"; }
for part_ in wipe-flash backup install boot partitions install-item install-zip install-add ubuntu-touch delete mount resize logs-modules unlock files archives addons; do
    . /system/bin/rb-do.d/$part_.sh || { fail "RobustBoot is damaged: rb-do.d/$part_.sh is missing"; }
done

cmd=$1; shift
# A path in /sdcard is the same file as in the internal storage: known by that name from here on
sdcard_src
for _a in "$@"; do shift; case "$_a" in /sdcard|/sdcard/*) _a=$_si${_a#/sdcard} ;; esac; set -- "$@" "$_a"; done
# One operation at a time: two installs share /tmp/rb-zitem, the plan file and the partition table (santoni,
# 2026-12-16: a second install cleared the first one's folder as it stored its boot item). A second one is refused
# without touching the first one's status; a lock left by a killed run is taken over.
case $cmd in
mount|mount-storage) trap sdcard_follow EXIT ;;
*)  # the lock: a link naming this process (making a link fails when one exists; mkdir here does not)
    if ! ln -s $$ /tmp/rb-op.lock 2>/dev/null; then
        lp=$(readlink /tmp/rb-op.lock 2>/dev/null)
        if [ -n "$lp" ] && kill -0 "$lp" 2>/dev/null; then
            echo "rb-do: another operation is running (pid $lp): $cmd refused" >&2
            echo "[$(date +%T)] REFUSED $cmd: another operation is running (pid $lp)" >> $LOG
            exit 75
        fi
        rm -rf /tmp/rb-op.lock; ln -s $$ /tmp/rb-op.lock || exit 75
    fi
    sdcard_follow
    # the kernel write guard again at the end: a table change makes new partition devices, writable
    SIDE=""; rs_parts=""; UNDO=""; UNDO_ITEM=""; MADE_NOW=""; MADE_DISK=""; GONE=""; STILL=""; AS_DEV=""; OWN_DEV=""; trap '_rc=$?; bk_go; props_as phone; links_back; restore_open; unlock_parts; super_back; undo_new $_rc; sdcard_follow; [ -f /tmp/rb-lent ] && { _l=$(tail -1 $ST); boot_back; echo "$_l" >> $ST; }; sh /system/bin/rb-part-class.sh --apply >> $LOG 2>&1; rm -f /tmp/rb-op.lock /tmp/rb-op.lock.plan; sh /system/bin/rb-cores.sh low; job_keep $_rc; side_end $_rc' EXIT
    sh /system/bin/rb-cores.sh work ;;
esac
# What it did is kept on /cache, for a report after a restart (rb-report.sh): every job that changes systems or partitions, and
# every one that failed; the newest 20, the end of each when it is long
job_keep() {
    [ -n "$JOB_AT" ] || return 0; case $1:$cmd in 0:install*|0:partition|0:part-*|0:resize-part|0:grow|0:lp|0:flash|0:restore|0:delete-item|0:wipe*|0:format|0:repair|0:rb-*) k_=ok ;; 0:*) return 0 ;; *) k_=fail ;; esac
    grep -q ' /cache ' /proc/mounts || return 0; jd=/cache/robustboot/job-logs; mkdir -p $jd 2>/dev/null || return 0
    jl=$(ls $jd | sort | tail -1); jn=$(echo "${jl%%-*}" | sed 's/^0*//'); case $jn in *[!0-9]*) jn=0 ;; esac; jn=$(printf '%04d' $((${jn:-0} + 1)))
    { cat $ST; echo "== log, RobustBoot $(sed -n 's/^ro.robustboot.version=//p' /rb/prop.default)"; tail -c +$((JOB_AT + 1)) $LOG | tail -c 400000; } 2>/dev/null | $BB gzip -c > $jd/$jn-$cmd-$k_.txt.gz 2>/dev/null ||
        rm -f $jd/$jn-$cmd-$k_.txt.gz
    for j_ in $(ls $jd | sort -r | tail -n +21); do rm -f "$jd/$j_"; done
}
# a plan is read more than once during an operation: it is read from a private copy, so a plan written meanwhile
# (the screen, for the next one) cannot change this one halfway
case $cmd in
partition|install-item|install-zip|install-sysimg)
    [ -r "$1" ] && sed "s#=/sdcard/#=$_si/#" "$1" > /tmp/rb-op.lock.plan && set -- /tmp/rb-op.lock.plan ;;
esac
[ "$cmd" = mount ] || [ "$cmd" = mount-storage ] || rm -f $CX
# does it read the zip on the computer (core/rb-sideload)?
if [ -s /tmp/rb-side.zip ]; then
    case $cmd in
    install|flash|install-add|addon-add) [ "$1" != "$(cat /tmp/rb-side.zip)" ] || SIDE=1 ;;
    install-item|install-zip|install-sysimg) ! grep -qF "$(cat /tmp/rb-side.zip)" "$1" || SIDE=1 ;;
    esac
    [ -z "$SIDE" ] || : > /tmp/rb-side.use
fi
: > $ST; JOB_AT=$(stat -c %s $LOG 2>/dev/null || echo 0); echo "== rb-do $cmd $* ($(date))" >> $LOG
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
   ! tr '\000' '\n' < /proc/device-tree/compatible | grep -qxF "$(echo "$_dtc" | tr ' ' '\n')"; then
    _why="this RobustBoot is built for $(sed -n 's/^DEVICE_NAME=//p' /rb/device.env | tr -d '"'), not this phone ($(tr '\000' ' ' < /proc/device-tree/compatible))"
    _why_all=1
elif [ "$_dst" = unverified ]; then
    _why="this phone's profile is not confirmed on a real phone yet"
fi
if [ -n "$_why" ]; then
    case $cmd in
    mount|mount-storage|unmount|save-logs|unlock-data|open-saved|unlock-files|backup|copy-file|move-file|copy-list|move-list|extract|zip|checksum|rename-file|delete-file|delete-list|can-write|usb-drive|fastbootd|addon-add|addon|delete-snapshot|rename-item) ;;
    # unverified: writes inside known partitions (each checked by guard); no table changes, no RobustBoot in boot
    flash|format|wipe|wipe-list|restore|install|repair|grow|wipe-part) [ -n "$_why_all" ] && fail "refused: $_why: RobustBoot writes no partition on it" ;;
    *) [ -n "$_why_all" ] && fail "refused: $_why: RobustBoot writes no partition on it"
       fail "refused: $_why: partition table changes, systems and RobustBoot in boot wait until it is confirmed" ;;
    esac
fi
case $cmd in
flash)   [ $# = 2 ] || fail "usage: flash <image> <partition>"; op_flash "$@" ;;
format)  [ $# -ge 2 ] || fail "usage: format <partition> <fs> [label]"; op_format "$@" ;;
wipe)    case $1 in cache) op_wipe_cache ;; data) op_factory_reset "$2" ;; everything) op_wipe_data ;; dalvik) op_wipe_dalvik ;; *) fail "wipe cache, data or dalvik" ;; esac ;;
backup)  [ $# -ge 2 ] || fail "usage: backup <folder> <partition>..."; op_backup "$@" ;;
restore) [ $# -ge 2 ] || fail "usage: restore <folder> <partition>..."; op_restore "$@" ;;
copy-file) [ $# = 2 ] || fail "usage: copy-file <file or folder> <folder>"; op_copy_file "$1" "$2" ;;
copy-list) op_copy_list "" "$1" ;;
move-list) op_copy_list move "$1" ;;
extract) op_extract "$1" ;;
zip) op_zip "$1" ;;
checksum) op_checksum "$1" ;;
move-file) [ $# = 2 ] || fail "usage: move-file <file or folder> <folder>"; op_copy_file "$1" "$2" move ;;
unlock-data) op_unlock_data ;;
open-saved) op_open_saved ;;
unlock-files) op_unlock_files "$1" ;;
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
install-add) [ $# = 2 ] || fail "usage: install-add <zip> <item>"; op_install_add "$1" "$2" ;;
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
addon-add) [ $# = 2 ] || fail "usage: addon-add <zip> <place>"; op_addon_add "$1" "$2" ;;
addon) [ $# = 2 ] || fail "usage: addon <folder> on|off|remove"; op_addon "$1" "$2" ;;
delete-file) op_delete_file "$1" ;;
delete-list) op_delete_list ;;
rb-uninstall-boot) op_rb_uninstall_boot "$1" ;;
install-sysimg) [ $# = 1 ] || fail "usage: install-sysimg <plan>"; op_install_sysimg "$1" ;;
delete-item) [ $# -ge 1 ] || fail "usage: delete-item <id> [free]"; op_delete_item "$@" ;;
can-write) d=$(dev_of "$1") || fail "no partition $1"; guard $d; say "done allowed: $1 ($d)" ;;
*) fail "unknown command $cmd" ;;
esac
