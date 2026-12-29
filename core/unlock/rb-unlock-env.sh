#!/bin/sh
# rb-unlock-env.sh: the installed Android's own Keymaster, ready to use, in a read-only chroot (docs/design/UNLOCK.md).
#   rb-unlock-env.sh up [utc-time]   chroot at /tmp/ku: system/vendor/odm/product/system_ext, the modem firmware,
#                                    persist and /metadata, all read-only; binder; qseecomd started
#   rb-unlock-env.sh down            qseecomd stopped, everything unmounted
#   rb-unlock-env.sh unlock-user [n] the files of a user with a screen lock; the PIN or password comes on stdin
#   rb-unlock-env.sh mount           all of it: the metadata key, its dm-default-key mapping (rbdata), /data mounted
# RAM only: nothing is written to a partition (`mount` mounts /data itself read-write, as the OS does). The order matters: the Keymaster app is loaded into TrustZone once
# per power cycle and never unloaded, so qseecomd must have its listeners registered before the first Keymaster
# call (a first call without them left the app refusing every request with -24 until the next restart).
# The decrypt module is SELF-CONTAINED: it uses only its own frozen busybox and tools under $UNLOCK (installed at
# /rb/unlock), never /rb/bin (the rb-tools binaries, which are rebuilt/replaced independently). That keeps /data
# decryption working unchanged across rb-tools churn. The module is version-pinned (VERSION) and self-verifying
# (manifest.sha256). $UNLOCK/bin holds a busybox-applet symlink per command the script calls, so even bare commands
# (mount, dd, grep, ...) resolve to the frozen busybox, not the rb-tools one.
UNLOCK="$(CDPATH= cd -- "$(dirname -- "$0")" 2>/dev/null && pwd)"; [ -d "$UNLOCK" ] || UNLOCK=/rb/unlock
B="$UNLOCK/busybox"; [ -x "$B" ] || B=/rb/bin/busybox          # /rb/bin fallback only for dev use outside the image
case ":$PATH:" in *":$UNLOCK/bin:"*) ;; *) [ -d "$UNLOCK/bin" ] && PATH="$UNLOCK/bin:$PATH" ;; esac
export PATH
K=/tmp/ku
# Another installed Android than the phone's own (multi-boot): its partitions, from its boot item
#   RB_OS_SYS (its super), RB_OS_META (its /metadata), RB_OS_DATA (its /data): mounted at /mnt/rbos/<data partition>
OSD=${RB_OS_DATA:-userdata}
if [ -n "$RB_OS_SYS" ]; then PX="u-"; DM=/mnt/rbos/$OSD; DMN=rbdata-$OSD; LOCKED=/tmp/rb-data-locked.$OSD
else PX=""; DM=/data; DMN=rbdata; LOCKED=/tmp/rb-data-locked; fi
BIN=${RB_KM_DIR:-$UNLOCK}   # rb-km and rb-props-shim.so (bionic, built with the NDK)
log() { echo "rb-unlock-env: $*" >&2; }
fail() { log "$*"; exit 1; }
# Refuse to run a module whose frozen files do not match its pinned manifest (tamper / rb-tools drift / bad copy).
verify() {
    [ -f "$UNLOCK/manifest.sha256" ] || { log "no manifest.sha256 under $UNLOCK (dev mode) — skipping integrity check"; return 0; }
    ( cd "$UNLOCK" && "$B" sha256sum -c manifest.sha256 >/dev/null 2>&1 ) \
        || fail "decrypt module integrity check FAILED ($UNLOCK/manifest.sha256) — refusing to run"
    log "decrypt module verified (version $(cat "$UNLOCK/VERSION" 2>/dev/null))"
}
mnt() {   # dev dir fstype opts
    grep -q " $2 " /proc/mounts && return 0
    mkdir -p "$2" 2>/dev/null
    mount -t "$3" -o "$4" "$1" "$2" || fail "cannot mount $1 at $2"
}
running() {   # a process whose argv0 is exactly $1 (pgrep -f would also match our own shell)
    for p in /proc/[0-9]*; do
        a0=$({ $B tr '\0' ' ' < "$p/cmdline"; } 2>/dev/null | $B awk '{print $1}')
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
    verify
    [ -z "$RB_OS_SYS" ] || /rb/bin/rb-lp map /dev/block/by-name/$RB_OS_SYS $PX >/dev/null || fail "cannot map the system in $RB_OS_SYS"
    [ -e /dev/block/mapper/${PX}system ] || fail "the installed Android's logical partitions are not mapped"
    ( mnt /dev/block/mapper/${PX}system $K erofs ro ) 2>/dev/null || mnt /dev/block/mapper/${PX}system $K ext4 ro,noload
    for p in vendor odm product system_ext; do
        [ -e /dev/block/mapper/$PX$p ] || continue
        grep -q " $K/$p " /proc/mounts || mount -o ro /dev/block/mapper/$PX$p $K/$p || fail "cannot mount $p"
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
    # librpmb finds the eMMC by readlink("/dev/block/bootdevice"): it must be a symlink to the controller, as Android's
    # init makes it. As a plain directory the read fails ("Unable to read boot device (error no: 22)" in qseecomd.log),
    # TrustZone gets no RPMB, and the first Keymaster call answers -8, every later one -24, until the next restart.
    bd=$($B sed -n 's/.*androidboot\.boot_devices=\([^ ,]*\).*/\1/p' /proc/cmdline)
    [ -n "$bd" ] || { bd=$($B sed -n 's/.*androidboot\.bootdevice=\([^ ]*\).*/\1/p' /proc/cmdline); [ -n "$bd" ] && bd=soc/$bd; }
    if [ -n "$bd" ] && [ ! -L /dev/block/bootdevice ]; then
        mkdir -p "/dev/block/platform/$bd"
        [ -e "/dev/block/platform/$bd/by-name" ] || ln -s /dev/block/by-name "/dev/block/platform/$bd/by-name"
        [ -L /dev/block/bootdevice/by-name ] && rm -f /dev/block/bootdevice/by-name
        rmdir /dev/block/bootdevice 2>/dev/null
        [ -e /dev/block/bootdevice ] || ln -s "/dev/block/platform/$bd" /dev/block/bootdevice
    fi
    [ -L /dev/block/bootdevice ] || fail "/dev/block/bootdevice is not a symlink: TrustZone would have no RPMB"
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
    # Android 15 writes the old kind of map here (no property service: it takes the phone for one without Treble). That
    # one knows no APEX, and the vendor's libxml2 needs ICU from one
    lc=$K/linkerconfig/ld.config.txt
    if grep -q '^\[legacy\]' $lc 2>/dev/null && ! grep -q '/apex/com.android.i18n' $lc; then
        sed -i 's#^\(namespace.default.search.paths\) = .*#&\n\1 += /apex/com.android.i18n/${LIB}#' $lc
    fi
    # properties: the Android's own build properties (rb-props-shim.so reads them)
    if [ ! -s $K/tmp/rb-props ]; then
        cat $K/system/build.prop $K/vendor/build.prop $K/product/etc/build.prop \
            $K/odm/etc/build.prop $K/system_ext/etc/build.prop 2>/dev/null | grep -E '^[a-z][^=]*=' > $K/tmp/rb-props
        # the runtime props Android's init derives from the kernel cmdline: ro.boot.<x> for every androidboot.<x>,
        # and ro.hardware from androidboot.hardware. The vendor Keymaster/QSEE read these (e.g. ro.boot.verifiedbootstate
        # for the Root of Trust); without them the stock stack sees a half-built environment.
        for kv in $(cat /proc/cmdline 2>/dev/null); do
            case "$kv" in
                androidboot.*=*) k=${kv#androidboot.}; echo "ro.boot.${k%%=*}=${k#*=}"
                                 case "$kv" in androidboot.hardware=*) echo "ro.hardware=${kv#androidboot.hardware=}";; esac ;;
            esac
        done >> $K/tmp/rb-props
    fi
    # qseecomd runs as system (uid 1000) and sets vendor.sys.listeners.registered in this file: writable whatever the umask
    chmod 666 $K/tmp/rb-props
    # keymaster os_version/patchlevel: present FAR-FUTURE values, exactly as TWRP's prepdecrypt does (its
    # osver_twrp=99.87.36 / patchlevel_twrp=2099-12-31 defaults, kept because the device has a recovery partition).
    # KEY_NOT_YET_VALID (-24) is the TA refusing a key whose bound patchlevel is NEWER than the system's current one
    # (system looks rolled back). The REAL EvoX vendor patch (2017-04-01) is older than the key's, so it triggered
    # -24; a future patchlevel makes current >= key for every binding. Proven against live TWRP 2026-12-20. The shim
    # keeps the LAST line for a name, so these override the real build.prop values appended above.
    if ! grep -q '^# rb-patchlevel-override' $K/tmp/rb-props; then
        cat >> $K/tmp/rb-props <<'EOF'
# rb-patchlevel-override
ro.build.version.release=99.87.36
ro.build.version.release_or_codename=99.87.36
ro.system.build.version.release=99.87.36
ro.system.build.version.release_or_codename=99.87.36
ro.vendor.build.version.release=99.87.36
ro.vendor.build.version.release_or_codename=99.87.36
ro.product.build.version.release=99.87.36
ro.product.build.version.release_or_codename=99.87.36
ro.odm.build.version.release=99.87.36
ro.odm.build.version.release_or_codename=99.87.36
ro.system_ext.build.version.release=99.87.36
ro.system_ext.build.version.release_or_codename=99.87.36
ro.build.version.security_patch=2099-12-31
ro.vendor.build.security_patch=2099-12-31
EOF
    fi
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
    # it also set Linux's clock to what this Android last knew: RobustBoot's own is better
    [ -f /system/bin/rb-clock.sh ] && $B sh /system/bin/rb-clock.sh load
    km_svc u:r:hwservicemanager:s0      /system/bin/hwservicemanager                         hwsm
    km_svc u:r:servicemanager:s0        /system/bin/servicemanager                           sm
    km_svc u:r:hal_keymaster_default:s0 /vendor/bin/hw/android.hardware.keymaster@3.0-service km3
    # the installed /data's metadata key: on the partition its fstab mounts at /metadata (oem on this family); mounted
    # read-only for rb-km (never written)
    mkdir -p /tmp/md $K/tmp/md
    mdp=$(cat $K/vendor/etc/fstab.* $K/odm/etc/fstab.* 2>/dev/null | awk '$2=="/metadata" {print $1; exit}')
    mdp=/dev/block/by-name/${RB_OS_META:-$(basename "${mdp:-metadata}")}
    [ -e "$mdp" ] || fail "the partition with /data's key ($mdp) is not there"
    grep -q " /tmp/md " /proc/mounts || mount -t ext4 -o ro,noload "$mdp" /tmp/md 2>/dev/null || fail "cannot read $mdp"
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
            a0=$({ $B tr '\0' ' ' < "$p/cmdline"; } 2>/dev/null | $B awk '{print $1}')
            [ "$a0" = "$prog" ] && kill "$(basename "$p")" 2>/dev/null
        done
    done
    kill $(pidof qseecomd) 2>/dev/null
    # whatever else still runs in the chroot (time_daemon): it would keep the system's partitions in use
    for _sig in 15 9; do
        left=""; for p in /proc/[0-9]*; do [ "$($B readlink "$p/root" 2>/dev/null)" = $K ] && { kill -$_sig "${p#/proc/}" 2>/dev/null; left=1; }; done
        [ -z "$left" ] && break; sleep 0.5
    done
    for m in $(awk -v k="$K" '$2 == k || index($2, k "/") == 1 {print $2}' /proc/mounts | sort -r); do umount -l "$m" 2>/dev/null; done
    umount -l /tmp/md 2>/dev/null
    [ -z "$RB_OS_SYS" ] || /rb/bin/rb-lp dm-list | awk -v p="$PX" 'index($1, p) == 1 {print $1}' | while read -r n; do
        /rb/bin/rb-lp dm-remove $n >/dev/null 2>&1; done
    log "down"
}
# Android's file keys (fscrypt v2), with the Keymaster stack up and /data mounted: the system's DE key, each user's DE
# key, then each user's CE key (internal storage, app data) when that user has no screen lock. rb-fskey gives them to
# the kernel; they are gone when /data is unmounted. Works on copies in the chroot's tmpfs: nothing in /data is written.
# A user whose files stay locked gets a line in /tmp/rb-data-locked ("<user> <why>").
KD=$K/tmp/fk
# In RAM until the phone restarts, for root only: what the kernel was given, should the user delete this system and keep
# its files (core/scripts/rb-saved.sh). Never printed.
SK=/tmp/.rb-keys/$OSD
stash() { ( umask 077; mkdir -p $SK && chmod 700 /tmp/.rb-keys $SK && cp "$1" "$SK/$2" ); }   # key file, name
hex() { od -An -tx1 "$1" 2>/dev/null | tr -d ' \n'; }
vold_key() {   # folder with a Keymaster-wrapped key: installed, its identifier printed
    rm -rf $KD; mkdir -p $KD && chmod 700 $KD && cp "$1"/* $KD/ || return 1
    ( umask 077; km unwrap /tmp/fk /tmp/fk/.k ) >/dev/null 2>&1 && _id=$("$UNLOCK/rb-fskey" add $DM $KD/.k); r=$?
    [ $r = 0 ] && { stash $KD/.k fs-$_id; echo "$_id"; }
    rm -rf $KD; return $r
}
os_sql() {   # database in the chroot, query: with the installed Android's own sqlite3
    ANDROID_ROOT=/system ANDROID_DATA=/data ANDROID_I18N_ROOT=/apex/com.android.i18n \
    ANDROID_TZDATA_ROOT=/apex/com.android.tzdata LD_LIBRARY_PATH=/apex/com.android.i18n/lib64 \
        $B chroot $K /system/bin/sqlite3 "$1" "$2" 2>/dev/null
}
app() { "$B" chroot $K /system/bin/runcon u:r:vold:s0 /data/local/tmp/rb-sp "$@"; }
ce_key() {   # user [credential file]: 0 its CE key is installed; else the reason is printed (docs/design/UNLOCK.md, "File keys")
    ce=$DM/misc/vold/user_keys/ce/$1/current; sb=$DM/system_de/$1/spblob
    [ -f $ce/encrypted_key ] || { echo "no CE key found"; return 1; }
    rm -rf $KD; mkdir -p $KD && chmod 700 $KD
    cp $DM/system/locksettings.db* $DM/misc/keystore/persistent.sqlite* $sb/* $ce/* $KD/ 2>/dev/null
    h=$(os_sql /tmp/fk/locksettings.db "select value from locksettings where name='sp-handle' and user=$1")
    case "$h" in ''|*[!0-9-]*) echo "no synthetic password handle"; return 1 ;; esac
    id=$(printf '%016x' "$h")
    [ -f $KD/$id.spblob ] || { echo "no synthetic password blob"; return 1; }
    # the linker lets a program see the system's libcrypto from /data/local/tmp, not from the vendor test folder
    mkdir -p $K/data/local/tmp; cp "$UNLOCK/rb-sp" $K/data/local/tmp/ && chmod 755 $K/data/local $K/data/local/tmp $K/data/local/tmp/rb-sp
    str=""; tok=""
    [ -f $KD/$id.weaver ] && { echo "screen lock kept in a security chip (Weaver): not supported"; return 1; }
    if [ -f $KD/$id.pwd ]; then
        case "$(od -An -tx1 -N4 $KD/$id.pwd | tr -d ' \n')" in 00000001) k=pattern ;; 00000003) k=PIN ;; *) k=password ;; esac
        [ -s "$2" ] || { echo "screen lock $k"; return 1; }
        # Gatekeeper (TrustZone) says whether it is right, and counts wrong tries
        w=$(app stretch /tmp/fk/$id.pwd /tmp/fk/str /tmp/fk/gkpw < "$2" 2>&1) || { echo "${w#rb-sp: }"; return 1; }
        cp "$UNLOCK/rb-gk" $K/data/nativetest64/vendor/ && chmod 755 $K/data/nativetest64/vendor/rb-gk
        w=$(env $(preload) $B chroot $K /system/bin/runcon u:r:vold:s0 /data/nativetest64/vendor/rb-gk verify $((100000 + $1)) \
            /tmp/fk/$id.pwd /tmp/fk/gkpw /tmp/fk/tok 2>/dev/null); r=$?
        case $r in 0) str=/tmp/fk/str; tok=/tmp/fk/tok ;; 3) echo "wrong $k"; return 3 ;;
            4) echo "too many wrong tries: wait $(echo "$w" | sed -n 's/^wait //p') seconds"; return 4 ;;
            *) echo "Gatekeeper did not answer"; return 1 ;; esac
    fi
    # its name in keystore has the number as it is, the files' names have it with leading zeros: one install in 16 has one
    kb=$(os_sql /tmp/fk/persistent.sqlite "select hex(b.blob) from blobentry b join keyentry k on b.keyentryid=k.id where k.domain=2 and k.namespace=103 and k.alias='synthetic_password_$(printf '%x' "$h")' and b.subcomponent_type=0 order by b.id desc limit 1")
    [ -n "$kb" ] || { echo "its key is not in keystore"; return 1; }
    printf "$(echo "$kb" | sed 's/../\\x&/g')" > $KD/kb
    tail -c +3 $KD/$id.spblob > $KD/data
    ( umask 077; km gcm /tmp/fk/kb /tmp/fk/data /tmp/fk/outer $tok ) >/dev/null 2>&1 || { echo "Keymaster refused its key"; return 1; }
    w=$(app ce /tmp/fk $id /tmp/fk/outer /tmp/fk /tmp/fk/.k $str 2>&1) ||
        { echo "${w#rb-sp: }"; return 1; }
    got=$("$UNLOCK/rb-fskey" add $DM $KD/.k) || { echo "the kernel refused the key"; return 1; }
    [ -d $DM/media/$1 ] && [ "$("$UNLOCK/rb-fskey" policy $DM/media/$1 2>/dev/null)" != "$got" ] && { echo "the key is not the one its files need"; return 1; }
    stash $KD/.k fs-$got
    return 0
}
unlock_files() {
    rm -f $LOCKED
    [ -f $DM/unencrypted/key/encrypted_key ] || return 0      # no file-based encryption
    got=$(vold_key $DM/unencrypted/key) && [ "$got" = "$(hex $DM/unencrypted/ref)" ] ||
        { echo "0 the system's file key did not open" > $LOCKED; log "the system's file key did not open"; return 1; }
    for d in $DM/misc/vold/user_keys/de/*; do
        [ -d "$d" ] || continue
        u=${d##*/}
        vold_key $d >/dev/null || { echo "$u its device key did not open" >> $LOCKED; log "user $u: the device key did not open"; continue; }
        if why=$(ce_key $u); then log "user $u: files unlocked"
        else echo "$u $why" >> $LOCKED; log "user $u: files stay locked ($why)"; fi
        rm -rf $KD
    done
}

# /data behind metadata encryption: unwrap its key, map userdata with it (rb-dmkey, as vold does) and mount /data with
# the options of the OS's own fstab; then its files' keys (unlock_files). The key is only ever in the chroot's tmpfs, for as long as this runs.
mount_data() {
    grep -q " $DM " /proc/mounts && { log "/data is mounted already"; return 0; }
    ud=/dev/block/by-name/$OSD; key=$K/tmp/.mdkey
    [ -e $ud ] || fail "no $OSD partition"
    [ -e /sys/class/block/dm-0 ] && "$UNLOCK/rb-dmkey" unmap $DMN 2>/dev/null
    ( up ) || { down; fail "the installed Android's Keymaster did not start"; }
    line=$(cat $K/vendor/etc/fstab.* $K/odm/etc/fstab.* 2>/dev/null | awk '$2=="/data" && /metadata_encryption=/ {print; exit}')
    case "$line" in
    "") down; fail "the installed Android has no metadata-encrypted /data" ;;
    *wrappedkey*) down; fail "/data uses a hardware-wrapped key: not supported" ;;
    *metadata_encryption=aes-256-xts*) ;;
    *) down; fail "/data uses a cipher that is not supported" ;;
    esac
    rm -f $key
    ( umask 077; km unwrap /tmp/md/vold/metadata_encryption/key /tmp/.mdkey ) >&2
    [ "$(wc -c < $key 2>/dev/null)" = 64 ] || { rm -f $key; down; fail "Keymaster did not give the metadata key"; }
    # an update's checkpoint Android has not committed yet: a read-write mount would settle it behind Android's back
    ro=""; [ -e /tmp/md/vold/checkpoint ] && { ro=ro; log "Android has an unfinished checkpoint: /data read-only"; }
    # RB_UNLOCK_RO=1: look only; the partition itself is locked in the kernel too
    [ -z "$RB_UNLOCK_RO" ] || { ro=ro; $B blockdev --setro $ud && [ "$($B blockdev --getro $ud)" = 1 ] || fail "cannot lock $OSD"; }
    rm -rf $SK; stash $key md
    node=$("$UNLOCK/rb-dmkey" map $DMN $ud $key $ro); rm -f $key
    [ -n "$node" ] || { down; fail "cannot map userdata"; }
    i=0; while [ ! -b "$node" ] && [ $i -lt 50 ]; do i=$((i + 1)); sleep 0.1; done
    t=$(blkid "$node" 2>/dev/null | sed -n 's/.* TYPE="\([^"]*\)".*/\1/p')
    opts=$(cat $K/vendor/etc/fstab.* $K/odm/etc/fstab.* 2>/dev/null | awk -v t="$t" '$2=="/data" && $3==t {print $4; exit}')
    case "$t" in f2fs|ext4) ;; *) down; "$UNLOCK/rb-dmkey" unmap $DMN; fail "no file system behind the key (found: ${t:-none})" ;; esac
    echo "$t ${opts:-nosuid,nodev,noatime,inlinecrypt}" > $SK/mnt
    [ -n "$ro" ] && { opts=ro,inlinecrypt; [ $t = f2fs ] && opts=$opts,norecovery || opts=$opts,noload; }
    mkdir -p $DM
    mount -t $t -o "${opts:-nosuid,nodev,noatime,inlinecrypt}" "$node" $DM || { down; "$UNLOCK/rb-dmkey" unmap $DMN; fail "cannot mount /data"; }
    unlock_files >&2
    down
    log "/data is mounted ($t${ro:+, read-only})"
}
# The files of a user with a screen lock (/data is mounted): its PIN, password or pattern (dots as 1-9) on stdin
unlock_user() {
    grep -q " $DM " /proc/mounts || fail "/data is not mounted"
    [ -d $DM/misc/vold/user_keys/ce/$1 ] || fail "no user $1"
    ( up ) || { down; fail "the installed Android's Keymaster did not start"; }
    c=$K/tmp/.cred; ( umask 077; cat > $c )
    why=$(ce_key $1 $c); r=$?
    rm -rf $c $KD; down
    [ $r = 0 ] || { log "$why"; exit $r; }
    grep -v "^$1 " $LOCKED > $LOCKED.n 2>/dev/null; mv $LOCKED.n $LOCKED
    [ -s $LOCKED ] || rm -f $LOCKED
    log "user $1: files unlocked"
}
case "$1" in
mount) mount_data ;;
unlock-user) unlock_user "${2:-0}" ;;
up) shift; up "$@" ;;
km) shift; km "$@" ;;
verify) verify ;;
down) down ;;
*) echo "usage: rb-unlock-env.sh up [utc-time] | km <probe|selftest|chars DIR|unwrap DIR OUT> | mount | unlock-user [n] | verify | down" >&2; exit 2 ;;
esac
