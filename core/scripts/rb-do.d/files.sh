# Part of rb-do.sh, which reads it: copy, move and rename files.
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
writable() {   # folder: said before anything is started, not in the middle of it
    ( : > "$1/.rb-w.$$" ) 2>/dev/null && { rm -f "$1/.rb-w.$$"; return 0; }
    case "$1/" in
    /data/*) grep -q "unfinished checkpoint" /tmp/rb-unlock.log 2>/dev/null &&
                 fail "internal storage can only be read now: Android has not finished an update. Start Android once, then try again"
             fail "internal storage can only be read now" ;;
    *) fail "nothing can be written there: it is open for reading only, or full" ;;
    esac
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
    writable "$_dd" || exit 1
    [ -z "$_mv" ] || writable "$_sd" || exit 1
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

