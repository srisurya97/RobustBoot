# Part of rb-do.sh, which reads it: resize, grow and wipe one partition.
# resize.f2fs is fsck.f2fs called by that name (f2fs-tools picks the tool by its name): grows an unmounted f2fs
f2fs_grow() {
    ln -sf $B/fsck.f2fs /tmp/resize.f2fs
    run $B/fsck.f2fs -f -y $1; run /tmp/resize.f2fs $1; _r=$?
    rm -f /tmp/resize.f2fs
    [ $_r = 0 ] && run $B/fsck.f2fs -f $1
}
# resize-part <name> <bytes> <keep|ext4|f2fs|vfat|exfat|f2fs-android>: a partition made smaller or larger, its files
# kept (ext4, f2fs) or formatted. Smaller: as a shrink of the partition planner (the room after it becomes free).
# Larger: into the unallocated space right after it; its entry keeps its number, start, name, type and id. More than
# that: into the unallocated space right before it too. It then starts there, its files copied (move_front).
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
# move_front: $pn to the start of the room before it. Its bytes are copied to a partition made there for that
# (rb_move), read back and compared; one write of the table then gives $pn that place, and the old one is free. Until
# that write the old one is whole, so a phone that goes off in between has lost nothing.
move_drop() { [ ! -e $BYNAME/rb_move ] || part_delete $disk "" rb_move; }
move_front() {
    len=$sz
    if [ "$nfs" = keep ]; then
        if [ $((st - front)) -lt $sz ]; then   # it would be copied over itself: only what fits before it, first made that small
            [ "$f" = ext4 ] || fail "$f: to keep its files it needs $((sz / 2048)) MiB unallocated before it, there are $(( (st - front) / 2048 ))"
            len=$(( (st - front) / 2048 * 2048 ))
            say "step Making its filesystem $((len / 2048)) MiB, to copy it"
            run $B/e2fsck -f -y $d; [ $? -le 1 ] || fail "$pn has errors e2fsck could not fix (nothing changed)"
            run $B/resize2fs $d $((len / 2))K || fail "its files do not fit in the $((len / 2048)) MiB before it: nothing changed. Free some space in it, or format it"
        else
            say "step Checking its filesystem"
            case $f in ext4) run $B/e2fsck -f -y $d; [ $? -le 1 ] ;; f2fs) run $B/fsck.f2fs -f -y $d ;; esac || fail "$pn has errors that could not be fixed (nothing changed)"
        fi
        say "ok"
        printf 'disk=%s\nnew=rb_move %s none after=%s\n' $disk $((len * 512)) $prev > /tmp/rb-move.plan
        say "step Making room for the copy"; ( say() { case $1 in title*|ok*) ;; esac; echo "[$(date +%T)]    $*" >> $LOG; }; part_apply /tmp/rb-move.plan ) || exit 1
        num=$(cat /sys/class/block/$b/partition)   # part_apply has its own num
        t=$(dev_of rb_move) || fail "no partition rb_move"; tb=$(basename $t)
        [ "$(cat /sys/class/block/$tb/start)" = $front ] && [ "$(cat /sys/class/block/$tb/size)" -ge $len ] || { move_drop; fail "the room before it is too small (nothing changed)"; }
        say "step Copying it"
        track $((len * 512)) $BB dd if=$d of=$t bs=4194304 count=$((len * 512)) iflag=count_bytes,fullblock conv=fsync || { move_drop; fail "the copy failed: $pn is as it was"; }
        echo 3 > /proc/sys/vm/drop_caches
        say "step Comparing the copy"
        h1=$(sha_first $d $((len * 512))) h2=$(sha_first $t $((len * 512)))
        [ -n "$h1" ] && [ "$h1" = "$h2" ] || { move_drop; fail "the copy is not the same: $pn is as it was"; }
        say "ok the same sha256"
    fi
    say "step Saving the partition table"
    mkdir -p /cache/robustboot/gpt; snap=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S).gpt
    run $SGD --backup=$snap $dk || fail "cannot save the table"
    gpt_entries $dk > /tmp/rb-gpt.before || fail "cannot read the table"
    max=$($SGD -p $dk | sed -n 's/.*holds up to \([0-9]*\) entries.*/\1/p')
    say "step Writing the partition table"
    ea_=$(entry_args $dk $num $num $front $((front + newsec - 1))) || exit 1
    tnum=""; [ "$nfs" = keep ] && tnum=$(cat /sys/class/block/$tb/partition)
    run $SGD ${tnum:+-d $tnum} -d $num $ea_ $dk || fail "sgdisk refused the change (the table is unchanged)"
    $SGD -v $dk | grep -q "No problems found" || fail "the new table does not verify (saved table: $snap)"
    gpt_entries $dk > /tmp/rb-gpt.after || fail "cannot read the new table (saved table: $snap)"
    n=0
    while read -r i hex; do
        [ "$i" = $num ] || [ "$i" = "$tnum" ] && continue
        [ "$(sed -n "${i}p" /tmp/rb-gpt.after)" = "$i $hex" ] || fail "entry $i changed (saved table: $snap)"
        n=$((n + 1))
    done < /tmp/rb-gpt.before
    [ $n = $((max - $(echo $num $tnum | wc -w))) ] || fail "compared $n entries (saved table: $snap)"
    say "ok verified; the other $n entries are unchanged byte for byte"
    say "step Telling the kernel"
    for x in $tnum $num; do run $B/partx -d --nr $x $dk; done
    [ -z "$tnum" ] || { rm -f $BYNAME/rb_move; sed -i '/^rb_move$/d' $MADE; }
    kernel_add $disk $num $pn
    d=$(dev_of "$pn") || fail "no partition $pn"
    say "ok $((newsec / 2048)) MiB"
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
    [ ! -e $BYNAME/rb_move ] || { say "step Removing the copy an interrupted move left"; part_delete $disk "" rb_move; d=$(dev_of "$pn"); b=$(basename $d); num=$(cat /sys/class/block/$b/partition); }
    # larger: into the unallocated space right after it, then the one right before it
    nxt=$($SGD -p $dk | awk -v e=$((st + sz)) '$1 ~ /^[0-9]+$/ && $2 >= e {print $2}' | sort -n | head -1)
    lastu=$($SGD -p $dk | sed -n 's/.*last usable sector is \([0-9]*\).*/\1/p')
    lim=${nxt:-$((lastu + 1))}
    front=$st; prev=""
    if [ $((st + newsec)) -gt $lim ]; then   # not enough after it: from the end of the partition before it
        set -- $($SGD -p $dk | awk -v s=$st '$1 ~ /^[0-9]+$/ && $3 < s && $3 > e {e = $3; n = $1} END {print n, e}')
        [ -n "$2" ] && { front=$(( ($2 + 2048) / 2048 * 2048 ))
            prev=$($SGD -i $1 $dk | sed -n "s/^Partition name: '\(.*\)'\$/\1/p"); }
        over=$((front + newsec - lim))   # all of the room, asked for before its edges were rounded to whole MiB
        [ $over -gt 0 ] && [ $over -le 4096 ] && newsec=$(( (lim - front) / 2048 * 2048 ))
        [ $newsec -gt $sz ] || fail "no room beside it"
        [ $((front + newsec)) -le $lim ] || fail "only $(( (lim - front) / 2048 )) MiB fit between its neighbours"
    fi
    f=$(fs_of $d)
    if [ "$nfs" = keep ]; then
        case $f in ext4|f2fs) ;; *) fail "$pn is ${f:-raw data}: its files can be kept only on ext4 or f2fs (format it instead)" ;; esac
    fi
    say "step Unmounting $pn"
    unmount_dev $d; [ -z "$(mounts_of $d)" ] || fail "$pn is still mounted"
    say "ok"
    if [ $front != $st ]; then move_front
    else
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
    fi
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

