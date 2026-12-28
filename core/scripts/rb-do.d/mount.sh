# Part of rb-do.sh, which reads it: mount, USB drive, fastbootd, super, repair.
mnt_of() { mounts_of "$1" | tail -1; }
encrypted_by() {   # partition: a system's metadata encryption has it (its key in that system's meta partition)
    for it in $ITEMS/*/item; do
        [ -f "$it" ] || continue
        u=$(sed -n 's/^uses=//p' $it); case ",$u," in *",$1:data,"*) ;; *) continue ;; esac
        mp=$(echo "$u" | tr ',' '\n' | sed -n 's/:meta$//p' | head -1); [ -n "$mp" ] || continue
        md=$(dev_of $mp) || continue; tm=/tmp/rb-meta.$$; mkdir -p $tm
        if mount -t ext4 -o ro,noload $md $tm 2>/dev/null; then
            [ -e $tm/vold/metadata_encryption/key ] && k=1 || k=""
            umount $tm
            [ -n "$k" ] && { echo "$1 is encrypted by $(sed -n 's/^name=//p' $it) (its key is in $mp): it opens with Unlock in Storage. Its files are safe."; rmdir $tm; return; }
        fi
        rmdir $tm
    done
}
mounted_by_hand() { grep -qx "$1" /tmp/rb-mounted 2>/dev/null || echo "$1" >> /tmp/rb-mounted; }   # rb-model.sh lists it in Storage
op_mount() {
    d=$(dev_of "$1") || fail "no partition $1"; say "title Mount $1"
    [ -n "$(mnt_of $d)" ] && { mounted_by_hand "$1"; say "done already mounted at $(mnt_of $d)"; return; }
    f=$(fs_of $d)
    if [ -z "$f" ]; then
        why=$(encrypted_by $1); [ -n "$why" ] || fail "$1 holds no filesystem"
        [ -x /rb/unlock/rb-unlock-env.sh ] || fail "$why"
        op_unlock_data; return   # an Android's data: opening it is unlocking it, as Storage does
    fi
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
