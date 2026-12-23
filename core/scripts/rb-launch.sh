#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# Start a system through the launch slot: the boot menu's "start" (the default way).
#   rb-launch.sh <boot image: a file or a partition>     (LOAD_ONLY=1: stop before the restart, for tests)
# RobustBoot is in boot and starts first; the recovery partition is the launch slot. The chosen system's boot image
# is copied there (only when it differs) and the phone restarts with reason "recovery": the bootloader starts it as it
# starts any boot image (its own device tree, any kernel series, any ramdisk size). The reason is one-shot: when that
# system restarts, the phone comes back to RobustBoot in boot. The misc partition's bootloader message is emptied, so
# nothing sends every start to the slot.
# Progress goes to /tmp/rb-boot.status, one line per step ("ok <step>" or "fail <reason>"); rb-ui shows it.
img=$1
st=/tmp/rb-boot.status
BB=/rb/bin/busybox
SLOT=${RB_SLOT:-/dev/block/by-name/recovery}   # RB_SLOT: tests only
BOOT=/dev/block/by-name/boot
MISC=/dev/block/by-name/misc
: > $st
say() { echo "$*" >> $st; }
fail() { say "fail $*"; exit 1; }
u32() { $BB od -An -tu4 -j"$2" -N4 "$1" | tr -d ' \n'; }
# the used part of a boot image in a partition: header page + kernel + ramdisk + second + the device-tree block. At
# offset 40 header v0 has either a version (0-2) or, in older Qualcomm images, the size of a separate dt block
used() {
    _ps=$(u32 $1 36); _v=$(u32 $1 40); _n=$_ps
    for _s in $(u32 $1 8) $(u32 $1 16) $(u32 $1 24); do _n=$(( _n + (_s + _ps - 1) / _ps * _ps )); done
    [ "$_v" -gt 2 ] && _n=$(( _n + (_v + _ps - 1) / _ps * _ps ))
    [ "$_v" = 1 ] || [ "$_v" = 2 ] && _n=$(( _n + ($(u32 $1 1632) + _ps - 1) / _ps * _ps ))
    [ "$_v" = 2 ] && _n=$(( _n + ($(u32 $1 1648) + _ps - 1) / _ps * _ps ))
    echo $_n
}
cmdline_of() { { $BB dd if=$1 bs=1 skip=64 count=512; $BB dd if=$1 bs=1 skip=608 count=1024; } 2>/dev/null | tr -d '\000'; }

[ -r "$img" ] || fail "cannot read $img"
[ "$($BB dd if="$img" bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "not an Android boot image"
# one-shot: the system puts RobustBoot back into recovery as it starts (rb-do.sh launch-image). If that cannot be
# made for this image, it starts as it is: the power-up repair puts RobustBoot back then.
src=$img
rm -f /tmp/rb-launch.img
if sh /system/bin/rb-do.sh launch-image "$img" /tmp/rb-launch.img >/dev/null 2>&1 && [ -s /tmp/rb-launch.img ]; then
    img=/tmp/rb-launch.img; say "ok one-shot: RobustBoot goes back into recovery as it starts"
else
    say "ok one-shot not possible ($(sed -n 's/^fail //p' /tmp/rb-op.status | tail -1)): the power-up repair does it"
fi
if [ -b "$img" ]; then sz=$(used "$img"); else sz=$(stat -c %s "$img"); fi   # an item's file is the whole image
sha=$($BB head -c $sz "$img" | sha256sum | cut -c1-64)
say "ok read $(( sz / 1048576 )) MiB, sha256 $(echo $sha | cut -c1-12)"

# The slot is written only while RobustBoot is in boot: otherwise recovery is the only RobustBoot left
case " $(cmdline_of $BOOT) " in *" rb.slot=boot "*) ;; *) fail "RobustBoot is not in boot: the recovery partition is the only RobustBoot, so it is not used as the launch slot. Install RobustBoot to boot first" ;; esac
[ -b $SLOT ] || fail "no recovery partition"
room=$($BB blockdev --getsize64 $SLOT)
[ "$sz" -le "$room" ] || fail "the image is $(( sz / 1048576 )) MiB; the recovery partition holds $(( room / 1048576 )) MiB"
case " $(cmdline_of "$img") " in *" rb.slot=boot "*) fail "this is RobustBoot itself" ;; esac
say "ok check fits the recovery partition ($(( room / 1048576 )) MiB)"

# another RobustBoot than boot's in recovery (flashed there by the user) comes back after the start: rb-slot.sh
if [ -z "$RB_SLOT" ]; then . /system/bin/rb-slot.sh; s_keep $SLOT $BOOT || say "ok note: no room to keep recovery's RobustBoot: boot's goes there"; fi
if [ "$($BB head -c $sz $SLOT | sha256sum | cut -c1-64)" = "$sha" ]; then
    say "ok write already in the slot"
else
    $BB dd if="$img" of=$SLOT bs=1048576 count=$(( (sz + 1048575) / 1048576 )) conv=fsync 2>/dev/null || fail "write to recovery"
    sync
    [ "$($BB head -c $sz $SLOT | sha256sum | cut -c1-64)" = "$sha" ] || fail "the slot reads back different: not started"
    say "ok write copied and read back"
fi

# which system was started last: at the next power-up, a launch image still in recovery means it never started
it=$(dirname "$src")/item
nm=$(sed -n 's/^name=//p' "$it" 2>/dev/null)
[ -d /cache/robustboot ] && { echo "${nm:-$(basename "$src")}" > /cache/robustboot/last-launch; sync; }
# nothing in misc may send later starts to the slot (a left-over "boot-recovery" would)
$BB dd if=/dev/zero of=$MISC bs=1 count=96 conv=notrunc 2>/dev/null && sync
[ "$($BB dd if=$MISC bs=1 count=13 2>/dev/null | tr -d '\000')" = "" ] || fail "cannot clear the bootloader message in misc"
say "ok restart"
[ "$LOAD_ONLY" = 1 ] && exit 0
sleep 1
/system/bin/reboot recovery
sleep 10
fail "the restart did not happen"
