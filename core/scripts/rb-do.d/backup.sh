# Part of rb-do.sh, which reads it: backup and restore.
backup_undo() {   # cancelled: what this backup wrote goes, finished partitions too: part of a backup must not pass for one
    _bu=$(grep "^step " $ST | tail -1); CANCEL=0; say "step Removing the unfinished backup"
    for q in $made; do rm -f "$dir/$q.img.gz" "$dir/$q.img.gz".[0-9]*; bk_forget $q; done
    [ -s "$sums" ] || rm -f "$sums" "$dir/IMAGES" "$dir/LOCK"
    rmdir "$dir" 2>/dev/null; sync; [ -z "$_bu" ] || echo "$_bu" >> $ST   # the partition it stopped at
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
    for _bm in $(fs_on $1); do
        [ "$_bm" = /sdcard ] && continue   # /data's file system once more: frozen with it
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
    n_parts="$# partitions"; [ $# != 1 ] || n_parts="1 partition"
    say "title Back up $n_parts"
    mkdir -p "$dir" || fail "cannot make $dir"
    for p in "$@"; do
        d=$(dev_of "$p") || fail "no partition $p"
        case " $(fs_on $d) " in *" $(df_mount "$dir") "*) rmdir "$dir" 2>/dev/null; fail "$p holds the backup itself: leave it out, or save to the SD card or a USB drive" ;; esac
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
    say "done $n_parts, $(bk_size $all) in $(bk_size $packed): $dir"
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
    n_open=$(grep -c " /mnt/rbos/" /proc/mounts)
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
        case " $(fs_on $d) " in *" $(df_mount "$dir") "*) fail "$p holds the backup itself: copy it to the SD card first" ;; esac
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
    [ "$(grep -c " /mnt/rbos/" /proc/mounts)" = "$n_open" ] || { end=""; reopen_moved; }   # a system's data that was closed for it
    [ $# = 1 ] && say "done $1 is restored" || say "done $# partitions restored"
}

