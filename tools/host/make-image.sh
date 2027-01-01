#!/usr/bin/env bash
# Build a RobustBoot image from RobustBoot's own parts only: the device's RobustBoot kernel and a ramdisk made here
# (busybox init, rb-tools, adbd, rb-props, rb-ui and the scripts). No Android userspace, no blobs.
# Nothing here talks to a phone; test the result with `fastboot boot` before flashing it.
#   tools/host/make-image.sh <vendor/codename> <kernel Image.gz-dtb> <rb-ui binary> <model.txt> <out.img>
#   tools/host/make-image.sh <vendor/family>   <kernel Image.gz-dtb> <rb-ui binary> <model dir> <out.img>
# The second form is a family image: one image for every device of families/<vendor>/<family>/ (they share the
# kernel). Each device's profile goes in /rb/devices/<codename>/ and rb-init.sh picks the one whose
# DEVICE_DT_COMPATIBLE the phone's device tree lists. <model dir>/<vendor>/<codename>/model-phone.txt is each one's
# splash model (tools/ui/preview.sh). A device image is the same with one profile.
# <kernel> may be a name: mainline (Linux 7.4, the releases' kernel, docs/KERNEL.md) or 4.19 (KERNEL_VERSION, the older
# one). The ramdisk is the same with both.
# RBT=<rb-tools bundle> (default ../build/rb-tools-dist/rb-tools-<arch>-<march>.tar.zst)
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -eq 5 ] || { sed -n 4,6p "$0"; exit 2; }
DEV=$1 KERNEL=$2 UI=$3 MODEL=$4 OUT=$5
. tools/lib/device.sh
if [ ! -f "devices/$DEV/device.env" ] && [ -f "families/$DEV/family.env" ]; then
    MEMBERS=$(rb_list_devices | while read -r d; do
        [ "$(sed -n 's/^RB_FAMILY=//p' "devices/$d/device.env" | tr -d '"')" = "$DEV" ] && echo "$d"; done)
    [ -n "$MEMBERS" ] || { echo "family $DEV has no devices (RB_FAMILY=$DEV in devices/*/device.env)"; exit 1; }
    [ -d "$MODEL" ] || { echo "a family image needs the phones' models (tools/ui/preview.sh <vendor/codename> <backup folder>, once for each phone): none in $MODEL"; exit 1; }
else
    MEMBERS=$DEV
fi
# What goes in the boot image header and the shared files is the same for every member: refuse to build otherwise
IMAGE_KEYS="BOOT_PAGESIZE BOOT_KERNEL_ADDR BOOT_RAMDISK_ADDR BOOT_TAGS_ADDR BOOT_CMDLINE BOOT_HEADER_VERSION ARCH
            RB_TOOLS_ARCH RB_TOOLS_MARCH"
first=""; ENDMAX=""
for m in $MEMBERS; do
    ( rb_load_device "$m"
      for k in DISPLAY_DEVICE DISPLAY_PIXEL_FORMAT INPUT_TOUCH_NAME STORAGE_SD BOOT_PAGESIZE BOOT_KERNEL_ADDR \
               BOOT_RAMDISK_ADDR BOOT_TAGS_ADDR BOOT_CMDLINE DEVICE_CODENAME RB_TOOLS_ARCH RB_TOOLS_MARCH; do
        [ -n "${!k:-}" ] || { echo "$m: $k is not set (device.env or its family.env)"; exit 1; }
      done ) || exit 1
    sig=$(rb_load_device "$m"; for k in $IMAGE_KEYS; do echo "$k=${!k:-}"; done)
    if [ -z "$first" ]; then first=$m; firstsig=$sig
    elif [ "$sig" != "$firstsig" ]; then
        echo "$m and $first differ in the image header or CPU (one image cannot serve both):"
        diff <(echo "$firstsig") <(echo "$sig") | sed -n 's/^[<>] /  /p'; exit 1
    fi
    e=$(rb_load_device "$m"; echo "${RAMDISK_END_MAX:-}")   # the strictest bootloader limit of the members
    [ -n "$e" ] && { [ -z "$ENDMAX" ] || [ $((e)) -lt $((ENDMAX)) ]; } && ENDMAX=$e
done
rb_load_device "$first"   # the shared values (header, CPU, family files) come from here
RAMDISK_END_MAX=$ENDMAX
LABEL_PREFIX=$(cat VERSION)
KDIST=../build/kernel-dist/${RB_FAMILY:-$RB_DEVICE_ID}
case $KERNEL in
"${KERNEL_VERSION:-}") KERNEL=$KDIST/robustboot/$KERNEL_TARGET ;;
mainline)
    ML=$(rb_file kernel-mainline/source.env); [ -n "$ML" ] || { echo "$DEV has no mainline kernel"; exit 1; }
    . "$ML"; LABEL_PREFIX=ml; KERNEL=$KDIST/mainline-$MAINLINE_VERSION/$BOOT_KERNEL_FORMAT
    # The last kernel compiled may be another branch's trial: only the commit source.env names goes into an image
    KV=$(cat "$KDIST/mainline-$MAINLINE_VERSION/version.txt" 2>/dev/null || echo none); KG=${KV##*-g}
    case $MAINLINE_REV in "$KG"*) ;; *) [ -n "${RB_ANY_KERNEL:-}" ] || {
        echo "the compiled kernel is $KV, but this RobustBoot needs ${MAINLINE_REV:0:12}: run kernel-mainline/build.sh (a trial on purpose: RB_ANY_KERNEL=1)"; exit 1; } ;; esac ;;
esac
[ -f "$KERNEL" ] || { echo "no kernel $KERNEL"; exit 1; }
echo "kernel: $KERNEL"
[ $(( ${#BOOT_CMDLINE} + 13 )) -le 511 ] || { echo "BOOT_CMDLINE: no room for the boot marker in 511 characters"; exit 1; }
RBT=${RBT:-../build/rb-tools-dist/rb-tools-$RB_TOOLS_ARCH-$RB_TOOLS_MARCH.tar.zst}
RBT_IMAGE=${RBT_IMAGE:-robustboot-rbtools:1}
[ -f "$RBT" ] || { echo "rb-tools bundle $RBT not found (tools/rb-tools/build.sh)"; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
R=$T/root
mkdir -p "$R"/{proc,sys,dev,tmp,mnt,config,cache,data,metadata,persist,vendor,odm,usb_otg,sbin}
mkdir -p "$R"/system/{bin,etc} "$R"/rb/{bin,etc,init,keys,wifi}

# Built with rb-tools but not put in the image: busybox does the same (mount, umount, losetup, hexdump), or nothing in
# RobustBoot calls them
NOT_IN_IMAGE="bsdcpio gdisk mount umount losetup hexdump
 badblocks bsdcat bsdunzip chattr dump.exfat dumpe2fs e2freefrag e2image exfatlabel f2fs_io fatlabel filefrag fixparts
 lsattr mkfs.erofs sfdisk tune.exfat"
NOT_IN_IMAGE=$(echo $NOT_IN_IMAGE)
# 1. Tools: rb-tools (busybox, file system tools, adbd...), then RobustBoot's own small C tools, built static
zstd -dc "$RBT" | tar -x -C "$T"
for f in "$T"/rb-tools/bin/*; do case " $NOT_IN_IMAGE " in *" ${f##*/} "*) continue ;; esac; cp "$f" "$R/rb/bin/"; done
cp "$T/rb-tools/etc/mke2fs.conf" "$R/rb/etc/"
[ -x "$R/rb/bin/adbd" ] || { echo "the rb-tools bundle has no adbd: rebuild rb-tools (ONLY=adbd)"; exit 1; }
for src in core/rb-lp/rb-lp.c core/rb-addon/rb-addon.c core/rb-props/rb-props.c core/rb-reboot/rb-reboot.c core/rb-fdt/rb-fdt.c core/rb-sha256/sha256sum.c core/rb-writeback/rb-writeback.c core/rb-pack/rb-pack.c core/rb-fastbootd/rb-fastbootd.c core/unlock/rb-dmkey.c core/unlock/rb-fskey.c core/rb-simg/rb-simg.c core/rb-sideload/rb-sideload.c core/rb-show/rb-show.c; do
    docker run --rm -v "$PWD/$(dirname $src):/src:ro" -v "$R/rb/bin:/out" "$RBT_IMAGE" sh -c \
        "gcc -static -Os -Wall -Wextra -Werror -o /out/$(basename $src .c) /src/$(basename $src) -lz -lpthread && strip /out/$(basename $src .c)" ||
        { echo "cannot build $src"; exit 1; }
done
# Every busybox applet as a command in /system/bin (Android's paths: scripts and installers call them there), except
# the ones RobustBoot provides itself
APPLETS=$(docker run --rm -v "$R/rb/bin:/b:ro" "$RBT_IMAGE" /b/busybox --list)
for a in $APPLETS; do
    case $a in init|reboot|poweroff|halt|getprop|setprop|linuxrc) continue ;; esac
    ln -sf /rb/bin/busybox "$R/system/bin/$a"
done
mkdir -p "$R/rb/unlock"; mv "$R/rb/bin/rb-dmkey" "$R/rb/bin/rb-fskey" "$R/rb/unlock/"   # part of the unlock module (3b)
ln -sf /rb/bin/sha256sum "$R/system/bin/sha256sum"   # ours, not the applet: 15 times as fast
for t in "$R"/rb/bin/*; do n=${t##*/}; [ -e "$R/system/bin/$n" ] || ln -sf "/rb/bin/$n" "$R/system/bin/$n"; done
ln -sf /rb/bin/rb-props "$R/system/bin/getprop"
ln -sf /rb/bin/rb-props "$R/system/bin/setprop"
printf '#!/rb/bin/busybox sh\n# reboot [reason]: as Android'"'"'s (recovery, bootloader, edl...)\nexec /rb/bin/rb-reboot "${1:-}"\n' > "$R/system/bin/reboot"
chmod 755 "$R/system/bin/reboot"
# /bin is /system/bin (as on Android): busybox init gives its children PATH=/sbin:/usr/sbin:/bin:/usr/bin
ln -sf /system/bin "$R/bin"
ln -sf /rb/bin/busybox "$R/sbin/sh"

# 2. init: busybox init as PID 1, with RobustBoot's inittab and start scripts (core/init)
ln -sf /rb/bin/busybox "$R/init"
ln -sf /system/etc "$R/etc"
# /sdcard: the internal storage is mounted there while /data is open (rb-do.sh sdcard_follow)
[ -z "${STORAGE_INTERNAL:-}" ] || mkdir -p "$R/sdcard"
cp core/init/inittab "$R/system/etc/inittab"
cp core/init/rb-init.sh core/init/rb-hotplug.sh core/init/rb-adbd.sh "$R/rb/init/"
chmod 755 "$R"/rb/init/*.sh

# 3. RobustBoot: the scripts, rb-ui, the family's shared files, then each device's profile
for s in rb-img.sh rb-kernel.sh rb-clock.sh rb-fastboot.sh rb-saved.sh rb-do.sh rb-cores.sh rb-crashlog.sh rb-alog.sh rb-model.sh rb-wifi.sh rb-kexec-boot.sh rb-labels.sh rb-ui-start.sh rb-part-class.sh rb-addon.sh rb-report.sh rb-unzip.sh; do cp core/scripts/$s "$R/system/bin/"; done
cp "$UI" "$R/system/bin/rb-ui"
ln -sf /system/bin/rb-unzip.sh "$R/system/bin/unzip"   # ZIP64 as well
chmod 755 "$R"/system/bin/rb-*.sh "$R/system/bin/rb-ui"
mkdir -p "$R/system/bin/rb-do.d"; cp core/scripts/rb-do.d/*.sh "$R/system/bin/rb-do.d/"; chmod 644 "$R"/system/bin/rb-do.d/*.sh   # rb-do.sh reads them
cp core/scripts/os-types.conf core/scripts/qcom-partitions.conf "$R/rb/"
K=core/scripts/keys/ubports-archive-master.tar.xz   # the name rb-do.sh looks for; .gitignore leaves archives out of Git
[ -s $K ] || { echo "$K is missing. It is UBports' public key ring:"; echo "  curl -fo $K https://system-image.ubports.com/gpg/archive-master.tar.xz"; exit 1; }
cp core/scripts/keys/* "$R/rb/keys/"
cp CREDITS "$R/rb/"

# 3b. Decrypt module (/rb/unlock): a SELF-CONTAINED, version-pinned bundle that decrypts /data through the installed
# OS's own keymaster (docs/design/UNLOCK.md). It carries its OWN frozen busybox + a busybox-applet symlink per command it
# runs, plus its NDK-built tools, and depends on NOTHING under /rb/bin, so rb-tools updates never change or break it.
# The frozen busybox is the rb-tools one pinned by core/unlock/busybox.sha256 (a mismatch fails the build, forcing a
# conscious re-validation + re-pin). rb-unlock-env.sh self-verifies manifest.sha256 at start and refuses to run on drift.
UNLOCK_BIN_DIR=${UNLOCK_BIN_DIR:-../build/unlock}
U=$R/rb/unlock; mkdir -p "$U/bin"
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
cp "$R/rb/bin/busybox" "$U/busybox"   # a separate frozen copy: survives any later replacement of /rb/bin/busybox
want=$(awk '{print $1}' core/unlock/busybox.sha256); got=$(sha256 "$U/busybox" | awk '{print $1}')
[ "$want" = "$got" ] || { echo "decrypt module: rb-tools busybox ($got) != pinned ($want) in core/unlock/busybox.sha256;"; \
    echo "  re-validate /data decryption against the new busybox, then update the pin."; exit 1; }
for a in $APPLETS; do case $a in init|reboot|poweroff|halt|linuxrc) continue ;; esac; ln -sf ../busybox "$U/bin/$a"; done
cp "$UNLOCK_BIN_DIR/rb-props-shim.so" "$U/" || { echo "decrypt module: missing $UNLOCK_BIN_DIR/rb-props-shim.so (build core/unlock with the NDK)"; exit 1; }
cp "$UNLOCK_BIN_DIR/rb-km" "$U/"           || { echo "decrypt module: missing $UNLOCK_BIN_DIR/rb-km"; exit 1; }
cp "$UNLOCK_BIN_DIR/rb-gk" "$U/"           || { echo "decrypt module: missing $UNLOCK_BIN_DIR/rb-gk"; exit 1; }
cp "$UNLOCK_BIN_DIR/rb-sp" "$U/"           || { echo "decrypt module: missing $UNLOCK_BIN_DIR/rb-sp"; exit 1; }
cp core/unlock/rb-unlock-env.sh "$U/"; cp core/unlock/VERSION "$U/VERSION"
chmod 755 "$U/busybox" "$U/rb-unlock-env.sh" "$U/rb-km" "$U/rb-sp" "$U/rb-gk"
chmod 644 "$U/rb-props-shim.so" "$U/VERSION"
( cd "$U"; files="busybox rb-dmkey rb-fskey rb-sp rb-gk rb-props-shim.so rb-km rb-unlock-env.sh VERSION"; sha256 $files > manifest.sha256 )

# Files the family adds to the ramdisk (families/<id>/rootfs/, at the same path): the ROM's fstab (mount points for
# rb-do), anything else every member needs. Its Wi-Fi configuration goes to /rb/wifi.
copy_tree() { (cd "$1" && find . -type f | sed 's#^\./##') | while read -r f; do
                  mkdir -p "$2/$(dirname "$f")"; cp "$1/$f" "$2/$f"; done; }
[ -n "${FAMILY_DIR:-}" ] && [ -d "$FAMILY_DIR/rootfs" ] && copy_tree "$FAMILY_DIR/rootfs" "$R"
[ -n "${FAMILY_DIR:-}" ] && for f in "$FAMILY_DIR"/wifi/*; do [ -f "$f" ] && cp "$f" "$R/rb/wifi/"; done
# Each device's profile in /rb/devices/<codename>/: device.env (family's values with the device's over them),
# partitions.conf, model.txt (splash), prop.default (what zip installers' getprop reads), and its own wifi/ and
# rootfs/. rb-init.sh copies the phone's over /rb and / at start (core/init/rb-init.sh).
for m in $MEMBERS; do (   # a subshell each: no value of one device carries over to the next
    rb_load_device "$m"
    P=$R/rb/devices/$DEVICE_CODENAME; mkdir -p "$P"
    rb_flat_env > "$P/device.env"
    cp "$(rb_file partitions.conf)" "$P/partitions.conf"
    md=$MODEL; [ -d "$MODEL" ] && md=$MODEL/$m/model-phone.txt
    [ -f "$md" ] || { echo "$m: no model $md (tools/ui/preview.sh $m)"; exit 1; }
    grep -v "^backlight_led=" "$md" > "$P/model.txt"
    [ -n "${DISPLAY_BACKLIGHT_LED:-}" ] && echo "backlight_led=$DISPLAY_BACKLIGHT_LED" >> "$P/model.txt"
    for f in "$DEVICE_DIR"/wifi/*; do [ -f "$f" ] && { mkdir -p "$P/wifi"; cp "$f" "$P/wifi/"; }; done
    [ -d "$DEVICE_DIR/rootfs" ] && copy_tree "$DEVICE_DIR/rootfs" "$P/rootfs"
    # Properties for zip installers (rb-props): who this phone is, as a recovery reports it
    { echo "# RobustBoot's properties for $m (tools/host/make-image.sh); the bootloader's androidboot.* are added at start"
      echo "ro.product.device=$DEVICE_CODENAME"; echo "ro.build.product=$DEVICE_CODENAME"
      echo "ro.product.name=$DEVICE_CODENAME"; echo "ro.product.model=$DEVICE_NAME"
      echo "ro.product.manufacturer=${DEVICE_MAKER:-${DEVICE_NAME%% *}}"; echo "ro.product.brand=${DEVICE_MAKER:-${DEVICE_NAME%% *}}"
      # the CPU, as Android names it (installers such as GApps compare ro.bionic.arch with their own)
      case $ARCH in arm64) abi=arm64-v8a ;; arm) abi=armeabi-v7a ;; x86_64) abi=x86_64 ;; *) abi=$ARCH ;; esac
      echo "ro.product.cpu.abi=$abi"; echo "ro.product.cpu.abilist=$abi"; echo "ro.bionic.arch=$ARCH"
      echo "ro.product.vendor.device=$DEVICE_CODENAME"; echo "ro.product.system.device=$DEVICE_CODENAME"
      echo "ro.build.type=userdebug"; echo "ro.debuggable=1"; echo "ro.secure=0"; echo "ro.adb.secure=0"
      echo "ro.robustboot.version=$(cat VERSION)"
      # the build shown in About: the commit ("+" when files had changes) and the day the image was made
      echo "ro.robustboot.build=$(git rev-parse --short HEAD 2>/dev/null || echo local)$(git diff --quiet HEAD 2>/dev/null || echo +), $(date +%F)"
      [ -n "${SUPER_METADATA_PART:-}" ] && echo "ro.boot.dynamic_partitions=true"
      true
    } > "$P/prop.default"
    echo "profile: $m"
) || exit 1; done
rb_load_device "$first"; RAMDISK_END_MAX=$ENDMAX
# Version label in the header's name field: "<VERSION> <yymmddHHMM>" (16 bytes at most). RobustBoot compares the
# header id (SHA-1 of kernel + ramdisk; the boot copy keeps it) of boot and recovery, and shows this label.
LABEL="$LABEL_PREFIX $(date -u +%y%m%d%H%M)"
[ ${#LABEL} -le 16 ] || { echo "version label too long: $LABEL"; exit 1; }
echo "$LABEL" > "$R/rb/label.txt"
# How RobustBoot knows its own image in recovery and boot, whichever kernel it has
echo "$BOOT_CMDLINE" > "$R/rb/own-cmdline.txt"
# Wireless adb is on offer. (A build whose adbd cannot serve adb over the network writes the reason to
# /rb/no-wireless-adb: the ADB screen then shows it instead of a switch that would do nothing.) 2026-12-19: rb-tools'
# adbd answers adb over TCP (tested in an arm64 container, with and without its USB side); the on-phone tests that
# had failed connected from inside the phone through adbd itself (adb forward, nc in adb shell).

BOOTIMG_CMDLINE="$BOOT_CMDLINE" BOOTIMG_NAME="$LABEL" python3 tools/host/bootimg.py create "$OUT" "$KERNEL" "$R" \
    "$BOOT_PAGESIZE" "$BOOT_KERNEL_ADDR" "$BOOT_RAMDISK_ADDR" "$BOOT_TAGS_ADDR"
python3 tools/host/bootimg.py info "$OUT"
echo "ramdisk: $(du -sk "$R" | cut -f1) KiB unpacked"
# The bootloader starts nothing whose ramdisk runs past RAMDISK_END_MAX (device.env): blank screen, no adb
if [ -n "${RAMDISK_END_MAX:-}" ]; then
    END=$(python3 -c "import struct,sys; d=open(sys.argv[1],'rb').read(24); print(struct.unpack('<I',d[20:24])[0]+struct.unpack('<I',d[16:20])[0])" "$OUT")
    [ "$END" -le $((RAMDISK_END_MAX)) ] || { echo "ramdisk ends at $(printf 0x%x "$END"), past $RAMDISK_END_MAX: the bootloader will not start it"; rm -f "$OUT"; exit 1; }
    echo "ramdisk ends at $(printf 0x%x "$END") ($(( (RAMDISK_END_MAX - END) / 1024 )) KiB left before $RAMDISK_END_MAX)"
fi
shasum -a 256 "$OUT"
