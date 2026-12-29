# Part of rb-do.sh, which reads it: delete a system or a snapshot.
# keep: the user's files stay and open from now on without this system (rb-saved.sh); its data partition is not touched
op_delete_item() {   # id [free [keep]]: the boot item goes; with free, its partitions go too
    # free: each partition only this system uses is quick-formatted (its data is gone); one RobustBoot made is then
    # removed from the table, its space left unallocated. The phone's own partitions stay (formatted): the bootloader
    # and fastboot know them by name. Shared, firmware, identity and protected partitions are never touched.
    id=$1; it=$ITEMS/$id/item
    [ -n "$id" ] && [ -f "$it" ] || fail "no boot item $id"
    dnm=$(sed -n 's/^name=//p' $it)
    say "title Delete $dnm"
    b=$(dev_of boot) && ! is_rb_boot $b && [ "$(sha256sum < $ITEMS/$id/boot.img | cut -d' ' -f1)" = \
        "$(sha_first $b $(stat -c %s $ITEMS/$id/boot.img))" ] &&
        fail "$dnm is in the boot partition: the phone starts it. Install RobustBoot to boot first"
    fmt="" rm_="" odisk="" kept="" mnew=""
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
            w_=$(sh /system/bin/rb-saved.sh keep $pn "$dnm") || fail "its files cannot be kept: $w_. Nothing was deleted"
            say "ok they open without $dnm from now on, for anyone who holds this phone"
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
    # the table changed under them: open again, and listed in Storage as a deleted system's
    [ -z "$kept$mnew" ] || { end=""; reopen_moved; }
    say "done $dnm is deleted${kept:+; your files stay in:$kept}${fmt:+; emptied:$fmt}${rm_:+; unallocated now:$rm_}"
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

