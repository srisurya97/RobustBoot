#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here, so any size over 2 GiB came out wrong
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# Start a system from its boot image (header v0): the boot menu's "start". The kernel goes from this one straight into
# the system's (kexec), all in RAM: neither boot nor recovery is written, on any kernel RobustBoot itself runs.
#   rb-kexec-boot.sh <boot image: a file or a partition>
# Progress goes to /tmp/rb-boot.status, one line per step ("ok <step>" or "fail <reason>"); rb-ui shows it.
# The system gets what the bootloader would give it: its own device tree for this phone (rb-fdt), and the command line
# in the bootloader's order: the tree's own, the image's, then what the bootloader adds.
img=$1
st=/tmp/rb-boot.status
w=/tmp/rb-boot
BOOTFDT=/sys/firmware/fdt
BB=/rb/bin/busybox
KEEP=/cache/robustboot
: > $st
say() { echo "$*" >> $st; }
fail() { say "fail $*"; exit 1; }
u32() { $BB od -An -tu4 -j"$1" -N4 "$img" | tr -d ' \n'; }

[ -r "$img" ] || fail "cannot read $img"
[ "$($BB dd if="$img" bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "not an Android boot image"

# Only a fresh start can hand the phone over as the bootloader would. Two things last until a restart:
#   - /data was unlocked: TrustZone's Keymaster keeps the patch level the unlock gave it; the system could rewrite its
#     keys to it and lock itself out at its next real start (docs/design/UNLOCK.md)
#   - Wi-Fi was on: the chip runs on its own and goes on writing into memory that is the next kernel's
# Then RobustBoot restarts itself and starts the system first thing (rb-ui-start.sh reads start-next, once).
if [ -e /tmp/rb-keymaster-used ] || [ -e /tmp/rb-wifi-used ]; then
    [ -d $KEEP ] || fail "/cache is not mounted: restart RobustBoot, then start it from the menu"
    echo "$img" > $KEEP/start-next && sync && [ "$(cat $KEEP/start-next)" = "$img" ] || fail "cannot write to /cache"
    say "ok fresh RobustBoot restarts first ($([ -e /tmp/rb-keymaster-used ] && echo "/data was unlocked" || echo "Wi-Fi was on"))"
    sleep 1
    case " $(cat /proc/cmdline) " in *" rb.slot=boot "*) exec /rb/bin/rb-reboot ;; *) exec /rb/bin/rb-reboot recovery ;; esac
fi
say "ok fresh nothing to undo"
sh /system/bin/rb-cores.sh all   # the next kernel finds every core as at a normal start
rm -rf $w; mkdir -p $w
# A second bootloader in front of the system's own image (rb-img.sh) is not started: RobustBoot does its part, and
# reads from it which panel the phone has (rb-fdt). Newer headers are turned into the oldest one first.
. /system/bin/rb-img.sh
src=$img; loader=""
if [ "$(img_start "$src")" != 0 ]; then
    loader=$w/loader; $BB dd if="$src" of=$loader bs=$IMG_BEHIND count=1 2>/dev/null || fail "boot image read"
    say "ok loader a second bootloader is in front of it: skipped"
fi
case $loader$(u32 40) in 0) ;; *) img_plain "$src" $w/plain.img || fail "boot image header version $(u32 40): not handled"; img=$w/plain.img ;; esac
ks=$(u32 8); rs=$(u32 16); ps=$(u32 36); hv=$(u32 40)
[ "$hv" = 0 ] || fail "boot image header version $hv (only 0 to 2 are handled)"
kp=$(( (ks + ps - 1) / ps ))
$BB dd if="$img" of=$w/kernel bs=$ps skip=1 count=$kp 2>/dev/null && $BB truncate -s $ks $w/kernel || fail "kernel read"
$BB dd if="$img" of=$w/ramdisk bs=$ps skip=$(( 1 + kp )) count=$(( (rs + ps - 1) / ps )) 2>/dev/null &&
    $BB truncate -s $rs $w/ramdisk || fail "ramdisk read"
say "ok read $(( ks / 1048576 )) MiB kernel, $(( rs / 1024 )) KiB ramdisk, sha256 $(sha256sum $w/kernel | cut -c1-12)"

# Image.gz-dtb: a gzip stream with the device trees after it; kexec gets the plain Image and this phone's own tree
if [ "$($BB od -An -tx1 -N2 $w/kernel | tr -d ' \n')" = "1f8b" ]; then
    $BB gunzip -c < $w/kernel > $w/Image 2>/dev/null
    [ -s $w/Image ] || fail "kernel unpack"
else
    cp $w/kernel $w/Image
fi
say "ok unpack $(( $(stat -c %s $w/Image) / 1048576 )) MiB"

# The system's device tree: from the ones appended to its kernel, as the bootloader picks and fills it in. A gzipped
# kernel hides none of them: they come after it, as they are. An image without any (its tree elsewhere) can only take
# the running one, which suits kernels of the running one's series.
[ -s $BOOTFDT ] || fail "the running kernel does not show its device tree"
rm -f $w/dtb; targs=""
model=$(/rb/bin/rb-fdt $BOOTFDT $w/kernel $w/dtb $loader 2>$w/fdt.log); rc=$?
if [ $rc = 0 ]; then
    targs=$(echo "$model" | sed -n 2p); model=$(echo "$model" | sed -n 1p)
    say "ok tree $model"; [ ! -s $w/fdt.log ] || say "ok $(tail -1 $w/fdt.log)"
else
    kv=$(sh /system/bin/rb-model.sh --kver "$src" 2>/dev/null); rv=$(uname -r)
    [ $rc = 2 ] && [ "$(echo "$kv" | cut -d. -f1-2)" = "$(echo "$rv" | cut -d. -f1-2)" ] ||
        fail "no device tree for this phone in it ($(tail -1 $w/fdt.log)); its kernel is $kv"
    cat $BOOTFDT > $w/dtb; say "ok tree the running one (the image has none for this phone)"
fi

# What the bootloader added at this start comes after RobustBoot's own parameters in the command line it passed on
# (/chosen, not /proc/cmdline: a kernel adds its built-in ones there). They are found by name, not value: the
# bootloader may change values (LK turns buildvariant=userdebug into buildvariant=user).
own=$(cat /rb/own-cmdline.txt)
set -- $own
first=${1%%=*}
n_own=$#
post=""; state=pre; k=0
for p in $($BB tr -d '\000' < /proc/device-tree/chosen/bootargs); do
    name=${p%%=*}
    if [ $state = pre ] && [ "$name" = "$first" ]; then state=own; k=0; fi
    if [ $state = own ]; then
        k=$((k + 1))
        eval "want=\${$k}"
        [ "$name" = "${want%%=*}" ] || fail "RobustBoot's own command line is not in the bootloader's (at $p)"
        [ $k = $n_own ] && state=post
        continue
    fi
    [ $state = post ] && post="$post $p"
done
[ $state = post ] || fail "RobustBoot's own command line is not in the bootloader's"
tcmd=$( { $BB dd if="$img" bs=1 skip=64 count=512 2>/dev/null; $BB dd if="$img" bs=1 skip=608 count=1024 2>/dev/null; } | tr -d '\000')
# androidboot.mode from the bootloader says "recovery" (RobustBoot's own start): left out. The image's own is kept (a
# recovery image says recovery itself). "gpt" too: LK adds that word only to a start of recovery.
cmd="$targs $tcmd"
for p in $post; do case "$p" in androidboot.mode=*|gpt|rb.*) ;; *) cmd="$cmd $p" ;; esac; done
cmd=${cmd# }
echo "$cmd" > $w/cmdline
say "ok cmdline $(echo $cmd | wc -w) parameters"

# Where the kernel goes. kexec keeps off everything /proc/iomem calls reserved, and part of the running kernel is listed
# so: every system came to lie 64 MiB above the start of RAM. New kernels run anywhere; one before 4.6 loses the memory
# below itself (its header's flags, bit 3, are 0: "as close as possible to the start of RAM"). For such a kernel kexec
# reads the list without what lies inside the running kernel, which is over by then: the copy happens at the jump.
flags=$($BB od -An -tu8 -j24 -N8 $w/Image | tr -d ' \n')
if [ "$($BB dd if=$w/Image bs=1 skip=56 count=4 2>/dev/null)" = "ARMd" ] && [ $(( ${flags:-8} & 8 )) = 0 ]; then
    k0=$(sed -n 's/^ *\([0-9a-f]*\)-.*: Kernel code$/\1/p' /proc/iomem | head -1); k1=$(sed -n 's/^ *[0-9a-f]*-\([0-9a-f]*\) : Kernel data$/\1/p' /proc/iomem | head -1)
    if [ -n "$k0" ] && [ -n "$k1" ]; then
        while IFS= read -r l; do
            case $l in *" : reserved")
                r0=${l%%-*}; r0=${r0##* }; r1=${l#*-}; r1=${r1%% *}
                [ $((0x$r0)) -gt $((0x$k0)) ] && [ $((0x$r1)) -lt $((0x$k1)) ] && continue ;; esac
            echo "$l"
        done < /proc/iomem > $w/iomem
        $BB mount -o bind $w/iomem /proc/iomem && trap '$BB umount /proc/iomem 2>/dev/null' EXIT
    fi
fi
# --no-checks: kexec's own check of the copy runs with the caches off, and the watchdog's time runs meanwhile
/system/bin/kexec -l $w/Image --initrd=$w/ramdisk --dtb=$w/dtb --command-line="$cmd" --no-checks > $w/kexec.log 2>&1 ||
    fail "kexec load: $(tail -1 $w/kexec.log)"
$BB umount /proc/iomem 2>/dev/null; trap - EXIT
say "ok loaded"
lb=$(sh /system/bin/rb-labels.sh "$src" 2>/dev/null); [ -z "$lb" ] || { say "$lb"; echo "rb-$lb" > /dev/kmsg; }   # the persist partition's labels
# When and what: a phone that is back within two minutes did not get it going, and its menu then waits for a choice
if [ -d $KEEP ]; then
    nm=$(sed -n 's/^name=//p' "$(dirname "$src")/item" 2>/dev/null)
    echo "$(cat /sys/class/rtc/rtc0/since_epoch 2>/dev/null) ${nm:-$(basename "$src")}" > $KEEP/last-start
    echo "<2>robustboot: starts ${nm:-$(basename "$src")}" > /dev/kmsg   # read by rb-crashlog.sh when that system leaves no log
fi
sync
say "ok go"
sleep 1
[ ! -f /rb/before-handover.sh ] || sh /rb/before-handover.sh   # what this family of phones needs (families/*/rootfs)
# as a restart does it (programs ended, file systems read-only), then USB off the bus: its controller would go on
# writing what the computer sends into memory that is the next kernel's
exec /rb/bin/rb-reboot kexec
