# Part of rb-do.sh, which reads it: logs, Magisk modules, deleting files.
op_save_logs() {
    dir=$1; shift; say "title Save logs"; mkdir -p "$dir" || fail "cannot make $dir"
    for w in "$@"; do
        case $w in
        rb) cp /tmp/rb-op.log /tmp/rb-ui.log /tmp/rb-model.err /tmp/recovery.log /tmp/rb-boot.status /cache/robustboot/last-start "$dir/" 2>/dev/null; say "ok RobustBoot" ;;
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
    for _r in $(sed -n 's/^STORAGE_[A-Z]*=//p' /rb/device.env | tr -d '"') $(awk '$2 ~ "^/mnt/rb/[^/]+$" {print $2} $2 ~ "^/mnt/rbos/[^/]+$" {print $2 "/media/0"} $2 == "/data" {print $2}' /proc/mounts); do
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

