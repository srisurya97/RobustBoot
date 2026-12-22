#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here, so any size over 2 GiB came out wrong
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# Start a system from its boot image (header v0) with kexec: the boot menu's "start". RAM only; writes nothing.
#   rb-kexec-boot.sh <boot image: a file or a partition>        (LOAD_ONLY=1: stop after loading, for tests)
# Progress goes to /tmp/rb-boot.status, one line per step ("ok <step>" or "fail <reason>"); rb-ui shows it.
# The command line: what the bootloader put around RobustBoot's own (/proc/cmdline minus /rb/own-cmdline.txt),
# with the target image's own in between; androidboot.mode is left out (it would say "recovery").
img=$1
st=/tmp/rb-boot.status
w=/tmp/rb-boot
BB=/rb/bin/busybox
: > $st
say() { echo "$*" >> $st; }
fail() { say "fail $*"; exit 1; }
u32() { $BB od -An -tu4 -j"$1" -N4 "$img" | tr -d ' \n'; }

# After an unlock of /data in this boot TrustZone's Keymaster keeps the patch level the unlock gave it; a system started
# by kexec would see it and could rewrite its keys to it, locking itself out at its next real start (docs/UNLOCK.md)
[ -e /tmp/rb-keymaster-used ] && fail "/data was unlocked since the phone started: start it with kexec off (or restart first)"
sh /system/bin/rb-cores.sh all   # the next kernel finds every core as at a normal start
[ -r "$img" ] || fail "cannot read $img"
[ "$($BB dd if="$img" bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "not an Android boot image"
ks=$(u32 8); rs=$(u32 16); ps=$(u32 36); hv=$(u32 40)
[ "$hv" = 0 ] || fail "boot image header version $hv (only 0 is handled)"
rm -rf $w; mkdir -p $w
kp=$(( (ks + ps - 1) / ps ))
$BB dd if="$img" of=$w/kernel bs=$ps skip=1 count=$kp 2>/dev/null && $BB truncate -s $ks $w/kernel || fail "kernel read"
$BB dd if="$img" of=$w/ramdisk bs=$ps skip=$(( 1 + kp )) count=$(( (rs + ps - 1) / ps )) 2>/dev/null &&
    $BB truncate -s $rs $w/ramdisk || fail "ramdisk read"
say "ok read $(( ks / 1048576 )) MiB kernel, $(( rs / 1024 )) KiB ramdisk, sha256 $(sha256sum $w/kernel | cut -c1-12)"

# The running device tree is passed on: it suits kernels of the running one's series only. Another series (an older
# port's 3.18 kernel) needs its own tree with the bootloader's fixups, which kexec here does not make: refused, so the
# phone is not reset into a kernel that cannot start.
kv=$(sh /system/bin/rb-model.sh --kver "$img" 2>/dev/null); rv=$(uname -r)
kmm=$(echo "$kv" | cut -d. -f1-2); rmm=$(echo "$rv" | cut -d. -f1-2)
[ -z "$kmm" ] || [ "$kmm" = "$rmm" ] ||
    fail "its kernel is $kv; this phone's device tree suits $rmm kernels. Not started (nothing written): start it with fastboot boot from a computer for now"
# Image.gz-dtb: a gzip stream with the device trees after it; kexec gets the plain Image and this phone's own tree
if [ "$($BB od -An -tx1 -N2 $w/kernel | tr -d ' \n')" = "1f8b" ]; then
    $BB gunzip -c < $w/kernel > $w/Image 2>/dev/null
    [ -s $w/Image ] || fail "kernel unpack"
else
    mv $w/kernel $w/Image
fi
say "ok unpack $(( $(stat -c %s $w/Image) / 1048576 )) MiB"

# Find RobustBoot's own parameters in /proc/cmdline by name, not value: the bootloader may change values (LK turns
# buildvariant=userdebug into buildvariant=user). pre = before them, post = after them.
own=$(cat /rb/own-cmdline.txt)
set -- $own
first=${1%%=*}
n_own=$#
pre=""; post=""; state=pre; k=0
for p in $(cat /proc/cmdline); do
    name=${p%%=*}
    if [ $state = pre ] && [ "$name" = "$first" ]; then state=own; k=0; fi
    if [ $state = own ]; then
        k=$((k + 1))
        eval "want=\${$k}"
        [ "$name" = "${want%%=*}" ] || fail "RobustBoot's own command line is not in /proc/cmdline (at $p)"
        [ $k = $n_own ] && state=post
        continue
    fi
    if [ $state = pre ]; then pre="$pre $p"; else post="$post $p"; fi
done
[ $state = post ] || fail "RobustBoot's own command line is not in /proc/cmdline"
tcmd=$( { $BB dd if="$img" bs=1 skip=64 count=512 2>/dev/null; $BB dd if="$img" bs=1 skip=608 count=1024 2>/dev/null; } | tr -d '\000')
# androidboot.mode from the bootloader says "recovery" (RobustBoot's own start): left out. The image's own is kept (a
# recovery image says recovery itself).
cmd=""
for p in $pre; do case "$p" in androidboot.mode=*|rb.*) ;; *) cmd="$cmd $p" ;; esac; done
cmd="$cmd $tcmd"
for p in $post; do case "$p" in androidboot.mode=*|rb.*) ;; *) cmd="$cmd $p" ;; esac; done
cmd=${cmd# }
echo "$cmd" > $w/cmdline
say "ok cmdline $(echo $cmd | wc -w) parameters"

/system/bin/kexec -l $w/Image --initrd=$w/ramdisk --command-line="$cmd" > $w/kexec.log 2>&1 ||
    fail "kexec load: $(tail -1 $w/kexec.log)"
say "ok loaded"
[ "$LOAD_ONLY" = 1 ] && exit 0
sync
say "ok go"
sleep 1
/system/bin/kexec -e > $w/kexec-e.log 2>&1
fail "kexec -e returned: $(tail -1 $w/kexec-e.log)"
