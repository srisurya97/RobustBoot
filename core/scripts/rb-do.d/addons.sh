# Part of rb-do.sh, which reads it: plugins of RobustBoot itself (docs/design/ADDONS.md): files in a folder, no partition is changed.
addon_place() {   # RobustBoot's own folder in /cache, or RobustBoot/addons on a storage
    case $1 in
    /cache/robustboot/addons) grep -q ' /cache ' /proc/mounts || fail "/cache is not mounted" ;;
    */RobustBoot/addons) on_storage "$1" || fail "refused: plugins are kept on a storage (SD card, USB, internal) or in RobustBoot's own folder" ;;
    *) fail "refused: not a place for plugins" ;;
    esac
}
addon_dir() {   # an installed one's folder: only that is ever changed or removed
    _ap=${1%/*}; _ai=${1##*/}; addon_place "$_ap"
    case $_ai in ""|[!a-z]*|*[!a-z0-9-]*) fail "refused: not a plugin" ;; esac
    [ -f "$1/addon.prop" ] || fail "it is not there any more"
}
op_addon_add() {   # zip place
    say "title Add a plugin"; [ -f "$1" ] || fail "the zip is no longer there"; addon_place "$2"
    say "step Reading what it is"
    _al=$(sh /system/bin/rb-addon.sh look "$1") || fail "this zip is not a plugin"
    av() { echo "$_al" | sed -n "s/^$1=//p" | head -1; }
    _an=$(av no); [ -z "$_an" ] || fail "$(av name): $_an"
    _ai=$(av id); _as=$(av size); say "title Add $(av name) $(av version)"
    case $(av signature) in signed) say "ok signed by $(av signer)" ;; other) say "ok signed, with a key RobustBoot does not know" ;; *) say "ok not signed" ;; esac
    mkdir -p "$2" 2>> $LOG || fail "cannot write to $2"
    rm -rf "$2/.new" "$2/.old"   # left by one that was cut off
    [ "$(kib_free "$2")" -gt $((_as / 1024 + 1024)) ] || fail "it needs $((_as / 1048576 + 1)) MiB; there are $(($(kib_free "$2") / 1024)) MiB free"
    say "step Copying it"; mkdir "$2/.new" || fail "cannot write to $2"
    for _af in addon.prop addon.prop.asc; do /system/bin/unzip -p "$1" $_af 2>/dev/null | head -c 16384 > "$2/.new/$_af"; done
    [ -s "$2/.new/addon.prop.asc" ] || rm -f "$2/.new/addon.prop.asc"
    /system/bin/unzip -p "$1" addon.img 2>> $LOG | head -c "$_as" > "$2/.new/addon.img" || { rm -rf "$2/.new"; fail "it could not be copied"; }
    sync; echo 3 > /proc/sys/vm/drop_caches
    say "step Checking it"   # as it now lies on the storage
    _an=$(sh /system/bin/rb-addon.sh look "$2/.new" | sed -n 's/^no=//p')
    [ "$(sha256sum "$2/.new/addon.img" | cut -d' ' -f1)" = "$(sed -n 's/^sha256=//p' "$2/.new/addon.prop" | head -1 | tr -d '\r')" ] || _an=${_an:-"its files do not fit its check value: the zip is damaged"}
    [ -z "$_an" ] || { rm -rf "$2/.new"; fail "$_an"; }
    say "ok every byte is as its maker packed it"
    [ ! -e "$2/$_ai" ] || mv "$2/$_ai" "$2/.old" || { rm -rf "$2/.new"; fail "the old one could not be put aside"; }
    mv "$2/.new" "$2/$_ai" || { mv "$2/.old" "$2/$_ai" 2>/dev/null; fail "it could not get its place"; }
    rm -rf "$2/.old"; sync; say "done $(av name) $(av version) is installed: Home, plugins"
}
op_addon() {   # folder on|off|remove
    addon_dir "$1"; _an=$(sed -n 's/^name=//p' "$1/addon.prop" | head -1)
    case $2 in
    on) say "title Switch on $_an"; rm -f "$1/disable" ;;
    off) say "title Switch off $_an"; : > "$1/disable" || fail "cannot write there" ;;
    remove) say "title Remove $_an"; rm -rf "$1" || fail "cannot remove it"; rmdir "$_ap" 2>/dev/null ;;
    *) fail "unknown $2" ;;
    esac
    sync; say "done $_an: $2"
}
