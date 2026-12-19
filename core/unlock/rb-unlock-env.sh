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
running() {   # a process whose argv0 is exactly $1 (pgrep -f would also match our own shell)
    for p in /proc/[0-9]*; do
        a0=$($B tr '\0' ' ' < "$p/cmdline" 2>/dev/null | $B awk '{print $1}')
        [ "$a0" = "$1" ] && return 0
    done
    return 1
}
preload() { echo "RB_PROPS=/tmp/rb-props LD_PRELOAD=/data/nativetest64/vendor/rb-props-shim.so"; }
# A stock vendor daemon, in its own SELinux domain (runcon), inside the chroot. RobustBoot's init does not
# domain-transition, so everything is u:r:kernel:s0 by default and servicemanager refuses addService; runcon
# puts each where its policy expects it.
km_svc() {   # context  program  logname
    running "$2" && return 0
    (cd /; env $(preload) $B setsid chroot $K /system/bin/runcon "$1" "$2" </dev/null >/tmp/$3.log 2>&1 &)
    sleep 2
    running "$2" || log "warning: $3 did not stay up (see /tmp/$3.log)"
}
# The installed OS's own SELinux policy, loaded permissive: stock servicemanager/HAL check service_contexts and
# refuse to register without it. The kernel rejects a chunked write, so the whole policy goes in one dd block.
km_selinux() {
    [ -e /sys/fs/selinux/enforce ] || mount -t selinuxfs selinuxfs /sys/fs/selinux 2>/dev/null
    if [ ! -d /sys/fs/selinux/class/service_manager ]; then
        for p in $K/odm/etc/selinux/precompiled_sepolicy $K/vendor/etc/selinux/precompiled_sepolicy \
                 $K/system/etc/selinux/precompiled_sepolicy; do
            [ -f "$p" ] || continue
            dd if="$p" of=/sys/fs/selinux/load bs=4194304 2>/dev/null && break
        done
    fi
    echo 0 > /sys/fs/selinux/enforce 2>/dev/null   # permissive: denials are logged, never blocked
    mkdir -p $K/sys/fs/selinux
    grep -q " $K/sys/fs/selinux " /proc/mounts || mount -o bind /sys/fs/selinux $K/sys/fs/selinux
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
    # Linux clock: for file timestamps and as a hint only. The TrustZone secure clock is NOT taken from it
    # (proven: setting it to a future date never cleared KEY_NOT_YET_VALID). time_daemon (below) restores the
    # real secure clock from the offset the OS persisted.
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
    # the HIDL + keymaster stack, each in its own domain: hwservicemanager owns /dev/hwbinder, servicemanager
    # owns /dev/binder, then android.hardware.keymaster@3.0-service registers through hwservicemanager. Order
    # matters, and no malformed Keymaster call must come first: the TA loads once per power cycle and a bad first
    # call wedges it (every later request returns -24) until the next restart.
    km_selinux
    # Restore the TrustZone secure clock BEFORE any keymaster call. In recovery the TEE clock reads ~1970, so the
    # installed /data's metadata key fails as KEY_NOT_YET_VALID. The OS saved the real time as a generic-offset in
    # persist (/mnt/vendor/persist/time/ats_*, mounted above); time_daemon reads those and pushes the offset to the
    # TEE. It needs a writable /data/vendor/time (the chroot's tmpfs) and its socket dir. The modem time source is
    # absent in recovery, but the persisted offset alone is enough. The keymaster TA reads the secure clock on each
    # call, so having time_daemon set it first is what matters.
    mkdir -p $K/data/vendor/time $K/dev/socket
    # time_daemon reads the LIVE offset from /data/vendor/time (persist is only its backup). The chroot's /data is a
    # fresh tmpfs, so seed it from the offsets the OS saved in persist, or every base reads 0 and the clock stays 1970.
    cp $K/mnt/vendor/persist/time/ats_* $K/data/vendor/time/ 2>/dev/null
    km_svc u:r:time_daemon:s0 /vendor/bin/time_daemon timed
    km_svc u:r:hwservicemanager:s0      /system/bin/hwservicemanager                         hwsm
    km_svc u:r:servicemanager:s0        /system/bin/servicemanager                           sm
    km_svc u:r:hal_keymaster_default:s0 /vendor/bin/hw/android.hardware.keymaster@3.0-service km3
    # the installed /data's metadata key is in oem (/metadata); mount it read-only for rb-km (never written)
    mkdir -p /tmp/md $K/tmp/md
    grep -q " /tmp/md " /proc/mounts || mount -t ext4 -o ro,noload /dev/block/by-name/oem /tmp/md 2>/dev/null
    grep -q " $K/tmp/md " /proc/mounts || mount -o bind,ro /tmp/md $K/tmp/md
    log "ready"
}

# Run rb-km inside the chroot in vold's domain (the one that normally talks to keymaster for the metadata key).
#   rb-unlock-env.sh km probe | selftest | chars <dir> | unwrap <dir> <outfile>
km() {
    env $(preload) $B chroot $K /system/bin/runcon u:r:vold:s0 /data/nativetest64/vendor/rb-km "$@"
}
down() {
    for prog in /vendor/bin/hw/android.hardware.keymaster@3.0-service /system/bin/servicemanager \
                /system/bin/hwservicemanager; do
        for p in /proc/[0-9]*; do
            a0=$($B tr '\0' ' ' < "$p/cmdline" 2>/dev/null | $B awk '{print $1}')
            [ "$a0" = "$prog" ] && kill "$(basename "$p")" 2>/dev/null
        done
    done
    kill $(pidof qseecomd) 2>/dev/null
    for m in $(awk -v k="$K" '$2 == k || index($2, k "/") == 1 {print $2}' /proc/mounts | sort -r); do umount -l "$m" 2>/dev/null; done
    umount -l /tmp/md 2>/dev/null
    log "down"
}
case "$1" in
up) shift; up "$@" ;;
km) shift; km "$@" ;;
down) down ;;
*) echo "usage: rb-unlock-env.sh up [utc-time] | km <probe|selftest|chars DIR|unwrap DIR OUT> | down" >&2; exit 2 ;;
esac
