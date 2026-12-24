# Part of rb-do.sh, which reads it: archives (extract, zip) and the checksum of a file (rb-ui, Files).
# What is inside is unpacked as plain files of this storage: no owners, rights, devices or links that lead out of the folder.
storage_file() { on_storage "$1" || fail "refused: only files on a storage (SD card, USB, internal)"; [ -e "$1" ] || fail "$(basename "$1") is no longer there"; }
kib_free() { $BB df -kP "$1" | awk 'NR == 2 {print $4 + 0}'; }
op_extract() {   # archive: into a new folder beside it, named after it
    _a=$1; _an=$(basename "$_a"); say "title Extract $_an"; storage_file "$_a"
    _ad=$(dirname "$_a"); _to=${_an%.*}; case "$_to" in *.tar) _to=${_to%.tar} ;; esac
    [ -n "$_to" ] && [ "$_to" != "$_an" ] || _to="$_an files"
    [ ! -e "$_ad/$_to" ] || _to=$(free_name "$_ad" "$_to")
    can_cancel 1; say "step Looking inside"
    $B/bsdtar -tvf "$_a" > /tmp/rb-ar.list 2>> $LOG & finish $! || { rm -f /tmp/rb-ar.list; asked_to_stop && fail "Cancelled: nothing was written."; fail "$_an cannot be read as an archive (see the log)"; }
    set -- $(awk '{n++; s += $5; if ($5 > m) m = $5} END {printf "%d %.0f %.0f\n", n, s / 1024, m / 1024}' /tmp/rb-ar.list); rm -f /tmp/rb-ar.list
    [ "$1" -gt 0 ] || fail "$_an is empty"
    [ "$2" -le "$(kib_free "$_ad")" ] || fail "it needs $(($2 / 1024)) MiB; there are $(($(kib_free "$_ad") / 1024)) MiB free"
    [ "$3" -lt 4194304 ] || [ "$(fs_at "$_ad")" != vfat ] || fail "it holds a file of 4 GiB or more, and FAT32 cannot store one"
    say "ok $1 items, $(($2 / 1024)) MiB unpacked"; say "step Extracting"
    # under another name until all of it is there
    _p="$_ad/.rb-new.$$"; rm -rf "${_p:?}"; mkdir "$_p" 2>> $LOG || fail "cannot write there"
    track "$(stat -c %s "$_a")" $B/bsdtar -xf "$_a" -C "$_p" --no-same-owner --no-same-permissions --no-acls --no-xattrs --no-fflags; _r=$?
    if [ $_r = 130 ] || asked_to_stop; then rm -rf "${_p:?}"; fail "Cancelled: what was extracted is removed."; fi
    can_cancel 0
    if [ $_r != 0 ]; then
        [ -n "$(ls -A "$_p")" ] || { rm -rf "${_p:?}"; fail "nothing could be extracted (see the log)"; }
        say "ok note: some items could not be made here, a link on FAT for example (see the log)"
    fi
    like_folder "$_p" "$_ad"; mv "$_p" "$_ad/$_to" || fail "cannot name the folder"
    say "step Writing the rest to the storage"; sync; say "done extracted to $_to"
}
op_zip() {   # file or folder: <name>.zip beside it
    _a=${1%/}; _an=$(basename "$_a"); say "title Zip $_an"; storage_file "$_a"
    _ad=$(dirname "$_a"); _z="$_an.zip"; [ ! -e "$_ad/$_z" ] || _z=$(free_name "$_ad" "$_z")
    _kb=$($BB du -sk "$_a" | cut -f1); _p="$_ad/.rb-new.$$.zip"; can_cancel 1; say "step Packing"
    ( cd "$_ad" && exec true ) || fail "cannot open the folder"
    track $((_kb * 1024)) $B/bsdtar --format zip -cf "$_p" -C "$_ad" -- "$_an"; _r=$?
    if [ $_r != 0 ]; then rm -f "$_p"; asked_to_stop && fail "Cancelled: nothing was kept."; fail "cannot pack it: is there room for it? (see the log)"; fi
    say "step Checking it"; $B/bsdtar -tf "$_p" > /dev/null 2>> $LOG & finish $! || { rm -f "$_p"; asked_to_stop && fail "Cancelled: nothing was kept."; fail "the zip does not read back"; }
    can_cancel 0; like_folder "$_p" "$_ad"; $BB chmod 660 "$_p" 2>/dev/null; mv "$_p" "$_ad/$_z" || fail "cannot name the zip"
    sync; say "done $_z, $(($(stat -c %s "$_ad/$_z") / 1024)) KiB"
}
op_checksum() {   # file
    say "title SHA-256 of $(basename "$1")"; storage_file "$1"; [ -f "$1" ] || fail "not a file"
    can_cancel 1; say "step Reading it"; hash_of "$1" || { asked_to_stop && fail "Cancelled."; fail "it cannot be read"; }
    say "done $HASH"
}
