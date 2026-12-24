#!/system/bin/sh
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# rb-fastboot.sh <command> <argument> [received file]: what a fastboot command does (rb-fastbootd asks here).
# Every write goes through rb-do.sh: its refusals (bootloader, identity), its check afterwards, one job at a time.
# Answers: "i <text>" shown on the computer, then "o <text>" done or "f <text>" not done.
[ -x /rb/bin/busybox ] && export PATH=/system/bin:/rb/bin
BY=/dev/block/by-name; ST=/tmp/rb-op.status
cmd=$1; arg=$2; file=$3
o() { echo "o $*"; exit 0; }
f() { echo "f $*"; exit 1; }
dv() { sed -n "s/^$1=//p" /rb/device.env | tr -d '"'; }
super=$(dv SUPER_METADATA_PART)
layout() { [ -n "$super" ] && rb-lp dump $BY/$super 2>/dev/null; }
logical() { layout | awk -v n="$1" '$1 == "part" && $2 == n {print $4; f = 1} END {exit !f}'; }   # its size in bytes
clean() { case $1 in ''|*[!A-Za-z0-9_.-]*|.*) f "not a partition name: $1" ;; esac; }
gpt() { [ "$1" = super ] && [ ! -e $BY/super ] && [ -n "$super" ] && set -- $super; [ -e "$BY/$1" ] && echo $1; }   # "super" is this phone's
do_() {   # an rb-do.sh operation, its last words as the answer
    sh /system/bin/rb-do.sh "$@" </dev/null >/dev/null 2>&1; _r=$?
    [ $_r = 75 ] && f "another job is running on the phone: wait until it is done"
    _l=$(grep -E '^(done|fail) ' $ST 2>/dev/null | tail -1)
    [ $_r = 0 ] || f "${_l#fail }"
    sed -n 's/^ok note: /i /p' $ST
    o "${_l#done }"
}
want_size() { case $1 in ''|*[!0-9]*) f "a size in bytes is missing" ;; esac; }
var() {   # one variable; fails when there is none
    case $1 in
    version) echo 0.4 ;;
    version-bootloader) getprop ro.boot.bootloader RobustBoot ;;
    version-os|version-baseband) echo "" ;;
    product) dv DEVICE_CODENAME ;;
    serialno) getprop ro.serialno ;;
    secure) echo no ;;
    unlocked) echo yes ;;
    is-userspace) echo yes ;;
    slot-count) echo 0 ;;
    current-slot) echo "" ;;
    super-partition-name) echo "${super:-super}" ;;
    max-download-size) echo "${RB_FASTBOOT_MAX:-0x10000000}" ;;
    battery-soc) cat /sys/class/power_supply/battery/capacity 2>/dev/null || echo "" ;;
    battery-voltage) v=$(cat /sys/class/power_supply/battery/voltage_now 2>/dev/null); echo $((${v:-0} / 1000)) ;;
    has-slot:*) echo no ;;
    is-logical:*) clean "${1#*:}"; if logical "${1#*:}" >/dev/null; then echo yes; elif [ -n "$(gpt "${1#*:}")" ]; then echo no; else return 1; fi ;;
    partition-size:*) clean "${1#*:}"; if s=$(logical "${1#*:}"); then :
        else p=$(gpt "${1#*:}"); [ -n "$p" ] && s=$(blockdev --getsize64 $BY/$p) || return 1; fi; printf '0x%x\n' $s ;;
    # raw: the computer makes no file system of its own; erase does it here, with what Android's /data needs
    partition-type:*) clean "${1#*:}"; logical "${1#*:}" >/dev/null || [ -n "$(gpt "${1#*:}")" ] || return 1; echo raw ;;
    *) return 1 ;;
    esac
}
case $cmd in
getvar)
    if [ "$arg" = all ]; then
        for v in version product serialno secure unlocked is-userspace slot-count current-slot super-partition-name max-download-size \
                 version-bootloader battery-soc battery-voltage; do echo "i $v:$(var $v)"; done
        for p in $(layout | awk '$1 == "part" {print $2}'); do echo "i is-logical:$p:yes"; echo "i partition-size:$p:$(var partition-size:$p)"; done
        for l in $BY/*; do p=${l##*/}; logical $p >/dev/null && continue
            echo "i is-logical:$p:no"; echo "i partition-size:$p:$(var partition-size:$p)"; done
        o
    fi
    v=$(var "$arg") || f "unknown variable or partition"
    case $v in "f "*) echo "$v"; exit 1 ;; esac
    o "$v" ;;
flash)
    [ -n "$file" ] || f "nothing was sent"
    clean "$arg"
    if logical "$arg" >/dev/null; then do_ lp flash "$arg" "$file"; fi
    p=$(gpt "$arg"); [ -n "$p" ] || f "no partition $arg"
    # recovery is how this phone is rescued: only RobustBoot itself goes there from a computer
    if [ "$p" = recovery ] && ! dd if="$file" bs=1024 count=2 2>/dev/null | tr '\000' ' ' | grep -qF "$(cat /rb/own-cmdline.txt)"; then
        f "recovery holds RobustBoot: only a RobustBoot image is flashed there from here. On the phone: Files, Flash"
    fi
    do_ flash "$file" "$p" ;;
erase)
    clean "$arg"
    logical "$arg" >/dev/null && f "$arg is inside super: flash over it, or delete-logical-partition"
    p=$(gpt "$arg"); [ -n "$p" ] || f "no partition $arg"
    case $p in
    userdata) do_ wipe everything ;;   # emptied, with a new encryption key, as a factory reset
    cache) do_ wipe cache ;;
    boot|recovery) f "$p starts the phone: it is flashed, never erased" ;;
    $super) f "$p holds the systems: use update-super" ;;
    *) do_ wipe-part $p ;;
    esac ;;
create-logical-partition|resize-logical-partition)
    n=${arg%%:*}; s=${arg#*:}; clean "$n"; want_size "$s"
    [ -n "$super" ] || f "this phone has no super"
    do_ lp ${cmd%%-*} "$n" "$s" ;;
delete-logical-partition) clean "$arg"; [ -n "$super" ] || f "this phone has no super"; do_ lp delete "$arg" ;;
update-super)   # <super's name>[:wipe] with an installer's super_empty image
    [ -n "$file" ] || f "nothing was sent"
    [ -n "$super" ] || f "this phone has no super"
    case ${arg%%:*} in "$super"|super) ;; *) f "super is $super on this phone" ;; esac
    [ "${arg#*:}" = wipe ] || [ -z "$(layout | grep '^part ')" ] || f "super holds systems: only with --wipe-super"
    do_ lp new "$file" ;;
reboot|continue|reboot-bootloader|reboot-recovery|reboot-fastboot|powerdown)
    [ -L /tmp/rb-op.lock ] && kill -0 $(readlink /tmp/rb-op.lock) 2>/dev/null && f "a job is running on the phone: it would be cut off"
    case $cmd:$arg in
    reboot-bootloader:*|reboot:bootloader) t=reboot,bootloader ;;
    reboot-recovery:*|reboot:recovery) t=reboot,recovery ;;
    reboot-fastboot:*|reboot:fastboot) t=reboot,fastboot ;;
    powerdown:*) t=shutdown, ;;
    *) t=reboot, ;;
    esac
    ( sleep 1; setprop sys.powerctl $t ) </dev/null >/dev/null 2>&1 &
    o ;;
set_active) f "this phone has no slots" ;;
flashing|oem) f "not here: that is the bootloader's (fastboot reboot bootloader)" ;;
*) f "unknown command" ;;
esac
