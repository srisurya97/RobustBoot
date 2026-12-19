#!/usr/bin/env bash
# Build a RobustBoot image from RobustBoot's own parts only: the device's RobustBoot kernel and a ramdisk made here
# (busybox init, rb-tools, adbd, rb-props, rb-ui and the scripts). No TWRP base, no Android userspace, no blobs.
# Nothing here talks to a phone; test the result with `fastboot boot` before flashing it.
#   tools/host/make-image.sh <vendor/codename> <kernel Image.gz-dtb> <rb-ui binary> <model.txt> <out.img>
# RBT=<rb-tools bundle> (default ../build/rb-tools-dist/rb-tools-<arch>-<march>.tar.zst)
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -eq 5 ] || { sed -n 4,5p "$0"; exit 2; }
DEV=$1 KERNEL=$2 UI=$3 MODEL=$4 OUT=$5
. tools/lib/device.sh
rb_load_device "$DEV"   # the family's profile, then the device's over it
for k in DISPLAY_DEVICE DISPLAY_PIXEL_FORMAT INPUT_TOUCH_NAME STORAGE_SD BOOT_PAGESIZE BOOT_KERNEL_ADDR \
         BOOT_RAMDISK_ADDR BOOT_TAGS_ADDR BOOT_CMDLINE DEVICE_CODENAME RB_TOOLS_ARCH RB_TOOLS_MARCH; do
  [ -n "${!k:-}" ] || { echo "$DEV: $k is not set (device.env or its family.env)"; exit 1; }
done
[ $(( ${#BOOT_CMDLINE} + 13 )) -le 511 ] || { echo "BOOT_CMDLINE: no room for the boot marker in 511 characters"; exit 1; }
RBT=${RBT:-../build/rb-tools-dist/rb-tools-$RB_TOOLS_ARCH-$RB_TOOLS_MARCH.tar.zst}
RBT_IMAGE=${RBT_IMAGE:-robustboot-rbtools:1}
[ -f "$RBT" ] || { echo "rb-tools bundle $RBT not found (tools/rb-tools/build.sh)"; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
R=$T/root
mkdir -p "$R"/{proc,sys,dev,tmp,mnt,config,cache,data,metadata,persist,vendor,odm,usb_otg,sbin}
mkdir -p "$R"/system/{bin,etc} "$R"/rb/{bin,etc,init,keys,wifi}

# 1. Tools: rb-tools (busybox, file system tools, adbd...), then RobustBoot's own small C tools, built static
zstd -dc "$RBT" | tar -x -C "$T"
for f in "$T"/rb-tools/bin/*; do case ${f##*/} in bsdcpio|gdisk) continue ;; esac; cp "$f" "$R/rb/bin/"; done
cp "$T/rb-tools/etc/mke2fs.conf" "$R/rb/etc/"
[ -x "$R/rb/bin/adbd" ] || { echo "the rb-tools bundle has no adbd: rebuild rb-tools (ONLY=adbd)"; exit 1; }
for src in core/rb-lp/rb-lp.c core/rb-props/rb-props.c core/rb-reboot/rb-reboot.c; do
    docker run --rm -v "$PWD/$(dirname $src):/src:ro" -v "$R/rb/bin:/out" "$RBT_IMAGE" sh -c \
        "gcc -static -Os -Wall -Wextra -Werror -o /out/$(basename $src .c) /src/$(basename $src) && strip /out/$(basename $src .c)" ||
        { echo "cannot build $src"; exit 1; }
done
# Every busybox applet as a command in /system/bin (Android's paths: scripts and installers call them there), except
# the ones RobustBoot provides itself
APPLETS=$(docker run --rm -v "$R/rb/bin:/b:ro" "$RBT_IMAGE" /b/busybox --list)
for a in $APPLETS; do
    case $a in init|reboot|poweroff|halt|getprop|setprop|linuxrc) continue ;; esac
    ln -sf /rb/bin/busybox "$R/system/bin/$a"
done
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
cp core/init/inittab "$R/system/etc/inittab"
cp core/init/rb-init.sh core/init/rb-hotplug.sh core/init/rb-adbd.sh "$R/rb/init/"
chmod 755 "$R"/rb/init/*.sh

# 3. RobustBoot: the scripts, rb-ui, the device's facts
sed -e "s|@DISPLAY_DEVICE@|$DISPLAY_DEVICE|g" -e "s|@DISPLAY_PIXEL_FORMAT@|$DISPLAY_PIXEL_FORMAT|g" \
    -e "s|@INPUT_TOUCH_NAME@|$INPUT_TOUCH_NAME|g" -e "s|@STORAGE_SD@|$STORAGE_SD|g" \
    core/scripts/rb-ui-start.sh.in > "$R/system/bin/rb-ui-start.sh"
grep -q "@[A-Z][A-Z_]*@" "$R/system/bin/rb-ui-start.sh" && { echo "unfilled value in rb-ui-start.sh"; exit 1; }
for s in rb-do.sh rb-model.sh rb-wifi.sh rb-kexec-boot.sh rb-launch.sh; do cp core/scripts/$s "$R/system/bin/"; done
cp "$UI" "$R/system/bin/rb-ui"
chmod 755 "$R"/system/bin/rb-*.sh "$R/system/bin/rb-ui"
cp core/scripts/os-types.conf "$R/rb/"
cp core/scripts/keys/* "$R/rb/keys/"
rb_flat_env > "$R/rb/device.env"   # one file, the family's values with the device's over them
cp "$(rb_file partitions.conf)" "$R/rb/partitions.conf"
for f in ${FAMILY_DIR:+"$FAMILY_DIR"/wifi/*} "$DEVICE_DIR"/wifi/*; do [ -f "$f" ] && cp "$f" "$R/rb/wifi/"; done
grep -v "^backlight_led=" "$MODEL" > "$R/rb/model.txt"
[ -n "${DISPLAY_BACKLIGHT_LED:-}" ] && echo "backlight_led=$DISPLAY_BACKLIGHT_LED" >> "$R/rb/model.txt"
# Files the family and then the device add to the ramdisk (<dir>/rootfs/, at the same path; the device's win):
# the ROM's fstab (mount points for rb-do), anything else the phone needs
for o in ${FAMILY_DIR:+"$FAMILY_DIR/rootfs"} "$DEVICE_DIR/rootfs"; do
    [ -d "$o" ] || continue
    (cd "$o" && find . -type f | sed 's#^\./##') | while read -r f; do
        mkdir -p "$R/$(dirname "$f")"; cp "$o/$f" "$R/$f"
    done
done
# Properties for zip installers (rb-props): who this phone is, as a recovery reports it
{ echo "# RobustBoot's properties (tools/host/make-image.sh); the bootloader's androidboot.* are added at start"
  echo "ro.product.device=$DEVICE_CODENAME"; echo "ro.build.product=$DEVICE_CODENAME"
  echo "ro.product.name=$DEVICE_CODENAME"; echo "ro.product.model=$DEVICE_NAME"
  echo "ro.product.manufacturer=${DEVICE_NAME%% *}"; echo "ro.product.brand=${DEVICE_NAME%% *}"
  # the CPU, as Android names it (installers such as GApps compare ro.bionic.arch with their own)
  case $ARCH in arm64) abi=arm64-v8a ;; arm) abi=armeabi-v7a ;; x86_64) abi=x86_64 ;; *) abi=$ARCH ;; esac
  echo "ro.product.cpu.abi=$abi"; echo "ro.product.cpu.abilist=$abi"; echo "ro.bionic.arch=$ARCH"
  echo "ro.product.vendor.device=$DEVICE_CODENAME"; echo "ro.product.system.device=$DEVICE_CODENAME"
  echo "ro.build.type=userdebug"; echo "ro.debuggable=1"; echo "ro.secure=0"; echo "ro.adb.secure=0"
  echo "ro.robustboot.version=$(cat VERSION)"
  [ -n "${SUPER_METADATA_PART:-}" ] && echo "ro.boot.dynamic_partitions=true"
  true
} > "$R/rb/prop.default"
# Version label in the header's name field: "<VERSION> <yymmddHHMM>" (16 bytes at most). RobustBoot compares the
# header id (SHA-1 of kernel + ramdisk; the boot copy keeps it) of boot and recovery, and shows this label.
LABEL="$(cat VERSION) $(date -u +%y%m%d%H%M)"
[ ${#LABEL} -le 16 ] || { echo "version label too long: $LABEL"; exit 1; }
echo "$LABEL" > "$R/rb/label.txt"
echo "$BOOT_CMDLINE" > "$R/rb/own-cmdline.txt"
# adbd (4.2, rb-tools) opens the network port but does not complete the adb handshake over it yet (found
# 2026-12-19, docs/PLAN.md): the ADB screen says so instead of offering a switch that does nothing
echo "Not in this build yet: use USB" > "$R/rb/no-wireless-adb"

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
