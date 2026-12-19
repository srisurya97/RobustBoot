#!/bin/sh
# rb-unlock-env.sh: the installed Android's own Keymaster, ready to use, in a read-only chroot (docs/UNLOCK.md).
#   rb-unlock-env.sh up [utc-time]   chroot at /tmp/ku: system/vendor/odm/product/system_ext, the modem firmware,
#                                    persist and /metadata, all read-only; binder; qseecomd started
#   rb-unlock-env.sh down            qseecomd stopped, everything unmounted
# RAM only: nothing is written to a partition. The order matters: the Keymaster app is loaded into TrustZone once
# per power cycle and never unloaded, so qseecomd must have its listeners registered before the first Keymaster
# call (a first call without them left the app refusing every request with -24 until the next restart).
B=/rb/bin/busybox; K=/tmp/ku
BIN=${RB_KM_DIR:-/rb/unlock}   # rb-km and rb-props-shim.so (bionic, built with the NDK)
log() { echo "rb-unlock-env: $*" >&2; }
fail() { log "$*"; exit 1; }
mnt() {   # dev dir fstype opts
    grep -q " $2 " /proc/mounts && return 0
    mkdir -p "$2" 2>/dev/null
    mount -t "$3" -o "$4" "$1" "$2" || fail "cannot mount $1 at $2"
}

up() {
    [ -e /dev/block/mapper/system ] || fail "the installed Android's logical partitions are not mapped"
    mnt /dev/block/mapper/system $K erofs ro 2>/dev/null || mnt /dev/block/mapper/system $K ext4 ro,noload
    for p in vendor odm product system_ext; do
        [ -e /dev/block/mapper/$p ] || continue
        grep -q " $K/$p " /proc/mounts || mount -o ro /dev/block/mapper/$p $K/$p || fail "cannot mount $p"
    done
    grep -q " $K/dev " /proc/mounts || mount -o rbind /dev $K/dev
    grep -q " $K/proc " /proc/mounts || mount -t proc proc $K/proc
    grep -q " $K/sys " /proc/mounts || mount -o rbind /sys $K/sys
    for d in apex linkerconfig data tmp mnt; do grep -q " $K/$d " /proc/mounts || mount -t tmpfs -o mode=755 tmpfs $K/$d; done
    # the APEXes vendor programs need (bionic and the linker; ICU for libxml2), as apexd mounts them
    mkdir -p /tmp/ku-apex
    for a in com.android.runtime com.android.i18n; do
        grep -q " $K/apex/$a " /proc/mounts && continue
        mkdir -p $K/apex/$a
        [ -s /tmp/ku-apex/$a.img ] || $B unzip -p $K/system/apex/$a.apex apex_payload.img > /tmp/ku-apex/$a.img
        mount -o ro,loop /tmp/ku-apex/$a.img $K/apex/$a || fail "cannot mount the $a APEX"
    done
    # what the vendor's fstab mounts before qseecomd starts: the firmware (TrustZone apps) and persist
    mnt /dev/block/by-name/modem $K/vendor/firmware_mnt vfat ro,shortname=lower
    mnt /dev/block/by-name/persist $K/mnt/vendor/persist ext4 ro,noload
    # binder (binderfs), open to all as on Android; the devices qseecomd uses, given to system as ueventd does
    mkdir -p /dev/binderfs
    grep -q " /dev/binderfs " /proc/mounts || mount -t binder binder /dev/binderfs
    for b in binder hwbinder vndbinder; do ln -sf /dev/binderfs/$b /dev/$b; chmod 666 /dev/binderfs/$b; done
    mkdir -p $K/dev/binderfs
    grep -q " $K/dev/binderfs " /proc/mounts || mount -o bind /dev/binderfs $K/dev/binderfs
    chown 1000:1000 /dev/qseecom /dev/ion /dev/mmcblk0rpmb 2>/dev/null
    chmod 0660 /dev/qseecom /dev/mmcblk0rpmb; chmod 0664 /dev/ion
    # the linker's namespaces (init has linkerconfig write them)
    [ -s $K/linkerconfig/ld.config.txt ] || chroot $K /apex/com.android.runtime/bin/linkerconfig --target /linkerconfig 2>/dev/null
    # properties: the Android's own build properties (rb-props-shim.so reads them)
    [ -s $K/tmp/rb-props ] || cat $K/system/build.prop $K/vendor/build.prop $K/product/etc/build.prop \
        $K/odm/etc/build.prop 2>/dev/null | grep -E '^[a-z][^=]*=' > $K/tmp/rb-props
    mkdir -p $K/data/nativetest64/vendor   # the linker's vendor namespace: it may load the vendor's libraries
    cp $BIN/rb-km $BIN/rb-props-shim.so $K/data/nativetest64/vendor/ && chmod 755 $K/data/nativetest64/vendor/rb-km
    # the time (TrustZone takes it from the system clock): given, or left as it is
    [ -n "$1" ] && date -u -s "$1" >/dev/null
    if ! pidof qseecomd >/dev/null; then
        (ulimit -l 65536; cd /; RB_PROPS=/tmp/rb-props LD_PRELOAD=/data/nativetest64/vendor/rb-props-shim.so \
            $B setsid chroot $K /vendor/bin/qseecomd </dev/null >/tmp/qseecomd.log 2>&1 &)
    fi
    i=0
    while ! grep -q '^vendor.sys.listeners.registered=true' $K/tmp/rb-props; do
        i=$((i + 1)); [ $i -gt 100 ] && fail "qseecomd did not register its listeners (see /tmp/qseecomd.log)"
        sleep 0.1
    done
    log "ready"
}
down() {
    kill $(pidof qseecomd) 2>/dev/null
    for m in $(awk -v k="$K" '$2 == k || index($2, k "/") == 1 {print $2}' /proc/mounts | sort -r); do umount -l "$m" 2>/dev/null; done
    log "down"
}
case "$1" in
up) shift; up "$@" ;;
down) down ;;
*) echo "usage: rb-unlock-env.sh up [utc-time] | down" >&2; exit 2 ;;
esac
