# Part of rb-do.sh, which reads it: logs, deleting files.
op_save_logs() {
    dir=$1; shift; say "title Save logs"; mkdir -p "$dir" || fail "cannot make $dir"
    for w in "$@"; do
        case $w in
        rb) cp /tmp/rb-op.log /tmp/rb-ui.log /tmp/rb-model.err /tmp/recovery.log /tmp/rb-boot.status /cache/robustboot/last-start "$dir/" 2>/dev/null
            # Wi-Fi without the networks' names, addresses
            sed -e 's/^\(state: [a-z]*\) .*|.*/\1/; s/^\(state: \(connecting\|nojoin\)\) .*/\1/; /^udhcpc:/d' /tmp/rb-wifi.log > "$dir/rb-wifi.log" 2>/dev/null
            say "ok RobustBoot" ;;
        kernel) dmesg | sed -E 's/([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}/(address removed)/g; s/(serial(no|_number)[=: ]+)[^ ,]+/\1(removed)/g' > "$dir/kernel.txt"; say "ok kernel" ;;
        logcat) logcat -d > "$dir/logcat.txt" 2>/dev/null; say "ok logcat" ;;
        pstore) for f in /cache/robustboot/kernel-logs/*.gz; do [ -f "$f" ] && sh /system/bin/rb-alog.sh kept "$f" | gzip > "$dir/${f##*/}"; done; ls "$dir"/*.txt.gz >/dev/null 2>&1 && say "ok kept kernel logs: $(ls "$dir"/*.txt.gz | wc -l)"
                ok=""; for f in /sys/fs/pstore/*; do case $f in */pmsg*) ;; *) cp "$f" "$dir/" 2>/dev/null && ok=1 ;; esac; done   # pmsg: in the kept logs, without private data
                [ -n "$ok" ] && say "ok last boot (pstore)" || say "ok no pstore saved" ;;
        esac
    done
    sync; say "done saved in $dir"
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

