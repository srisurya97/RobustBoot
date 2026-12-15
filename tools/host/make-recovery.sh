#!/usr/bin/env bash
# Build a RobustBoot recovery image: a TWRP-based recovery image (header v0) with rb-ui added to its ramdisk.
# Nothing here talks to a phone; test the result with `fastboot boot` before flashing it.
#   tools/host/make-recovery.sh <vendor/codename> <base recovery.img> <rb-ui binary> <model.txt> <out.img>
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -eq 5 ] || { sed -n 2,4p "$0"; exit 2; }
DEV=$1 BASE=$2 UI=$3 MODEL=$4 OUT=$5
ENV=devices/$DEV/device.env
[ -f "$ENV" ] || { echo "no device profile $ENV"; exit 1; }
# shellcheck disable=SC1090
. "$ENV"
for k in DISPLAY_DEVICE DISPLAY_PIXEL_FORMAT INPUT_TOUCH_NAME STORAGE_SD; do
  [ -n "${!k:-}" ] || { echo "$ENV: $k is not set"; exit 1; }
done
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
sed -e "s|@DISPLAY_DEVICE@|$DISPLAY_DEVICE|g" -e "s|@DISPLAY_PIXEL_FORMAT@|$DISPLAY_PIXEL_FORMAT|g" \
    -e "s|@INPUT_TOUCH_NAME@|$INPUT_TOUCH_NAME|g" -e "s|@STORAGE_SD@|$STORAGE_SD|g" \
    core/recovery/rb-ui-start.sh.in > "$T/rb-ui-start.sh"
grep -q "@[A-Z][A-Z_]*@" "$T/rb-ui-start.sh" && { echo "unfilled value in rb-ui-start.sh"; exit 1; }
# The image's own model (the splash, and the fallback if rb-model.sh fails) also carries the device's display facts
grep -v "^backlight_led=" "$MODEL" > "$T/model.txt"
[ -n "${DISPLAY_BACKLIGHT_LED:-}" ] && echo "backlight_led=$DISPLAY_BACKLIGHT_LED" >> "$T/model.txt"
# RobustBoot's command line: the base image's, made to fit the 511 characters the bootloader reads (it ignores
# extra_cmdline: santoni cut the base's 516 to "buildvariant=user"), with room for " rb.slot=boot" (13) that marks
# the copy in the boot partition. earlycon (a serial console this phone does not expose) goes; buildvariant=user is
# what the kernel already got. The boot menu's kexec finds what the bootloader added around this.
python3 -c 'import sys; sys.path.insert(0, "tools/host"); import bootimg as B
c = B.cmdline(B.parse(open(sys.argv[1], "rb").read())).split()
c = [w for w in c if not w.startswith("earlycon=")]
c = ["buildvariant=user" if w.startswith("buildvariant=") else w for w in c]
print(" ".join(c))' "$BASE" > "$T/own-cmdline.txt"
OWN=$(cat "$T/own-cmdline.txt")
[ $(( ${#OWN} + 13 )) -le 511 ] || { echo "command line ${#OWN} characters: no room for the boot marker in 511"; exit 1; }
# kexec and busybox from rb-tools (build/rb-tools-dist, made by tools/rb-tools/build.sh)
RBT=${RBT:-../build/rb-tools-dist/rb-tools-aarch64-armv8-a.tar.zst}
[ -f "$RBT" ] || { echo "rb-tools bundle $RBT not found"; exit 1; }
zstd -dc "$RBT" | tar -x -C "$T"
# the device's own Wi-Fi files (devices/<id>/wifi/), if any
WIFI_FILES=$(for f in devices/$DEV/wifi/*; do [ -f "$f" ] && printf ' rb/wifi/%s=%s:644' "$(basename "$f")" "$f"; done)
# RobustBoot's own small tools (core/<tool>/<tool>.c), built static in the rb-tools image, into the bundle's bin
RBT_IMAGE=${RBT_IMAGE:-robustboot-rbtools:1}
for src in core/rb-lp/rb-lp.c; do
    docker run --rm -v "$PWD/$(dirname $src):/src:ro" -v "$T/rb-tools/bin:/out" "$RBT_IMAGE" sh -c \
        "gcc -static -Os -Wall -Wextra -Werror -o /out/$(basename $src .c) /src/$(basename $src) && strip /out/$(basename $src .c)" ||
        { echo "cannot build $src"; exit 1; }
done
# every rb-tools binary in /rb/bin (kexec also in /system/bin, where the scripts call it)
# bsdcpio and gdisk: nothing in RobustBoot uses them (busybox cpio, sgdisk), and the ramdisk has a size limit
TOOLS=$(for f in "$T"/rb-tools/bin/*; do case ${f##*/} in bsdcpio|gdisk) continue ;; esac
        printf ' rb/bin/%s=%s:755' "$(basename "$f")" "$f"; done)
# TWRP's splash shows RobustBoot's (the preview's splash screen, made with the same model): the first thing on the
# screen at start is RobustBoot, and rb-ui --splash takes over with the same picture
SPNG=$(ls "$(dirname "$MODEL")"/*-splash.png 2>/dev/null | head -1)
[ -n "$SPNG" ] || { echo "no *-splash.png next to $MODEL: run tools/ui/preview.sh first"; exit 1; }
read -r SW SH < <(python3 -c "import struct,sys; d=open(sys.argv[1],'rb').read(24); print(*struct.unpack('>II', d[16:24]))" "$SPNG")
cat > "$T/splash.xml" <<XML
<?xml version="1.0"?>
<recovery>
	<details><resolution width="$SW" height="$SH"/><author>RobustBoot</author><title>RobustBoot</title>
		<description>splash screen</description><themeversion>6</themeversion></details>
	<resources><image name="rbsplash" filename="rbsplash" retainaspect="1"/></resources>
	<pages><page name="splash">
		<background color="#03070a"/>
		<image><image resource="rbsplash"/><placement x="0" y="0"/></image>
	</page></pages>
</recovery>
XML
# Version label in the header's name field: "<VERSION> <yymmddHHMM>" (16 bytes at most). RobustBoot compares
# the header id (SHA-1 of kernel + ramdisk; the boot copy keeps it) of boot and recovery, and shows this label.
LABEL="$(cat VERSION) $(date -u +%y%m%d%H%M)"
printf '%s\n' "$LABEL" > "$T/label.txt"   # the running build knows its own label (/rb/label.txt)
[ ${#LABEL} -le 16 ] || { echo "version label too long: $LABEL"; exit 1; }
# gzip: the kernel unpacks it several times faster than the base image's lzma (7.4 s at every start)
BOOTIMG_CMDLINE="$OWN" BOOTIMG_NAME="$LABEL" RAMDISK_COMPRESSION=${RAMDISK_COMPRESSION:-gzip} python3 tools/host/bootimg.py ramdisk-add "$BASE" "$OUT" \
  "twres/splash.xml=$T/splash.xml:644" "twres/images/rbsplash.png=$SPNG:644" \
  "system/bin/kexec=$T/rb-tools/bin/kexec:755" $TOOLS "rb/etc/mke2fs.conf=$T/rb-tools/etc/mke2fs.conf:644" \
  "system/bin/rb-do.sh=core/recovery/rb-do.sh:755" "system/bin/rb-model.sh=core/recovery/rb-model.sh:755" \
  "system/bin/rb-wifi.sh=core/recovery/rb-wifi.sh:755" $WIFI_FILES \
  "rb/device.env=$ENV:644" "rb/partitions.conf=devices/$DEV/partitions.conf:644" "rb/os-types.conf=core/recovery/os-types.conf:644" \
  "rb/keys/ubports-archive-master.tar.xz=core/recovery/keys/ubports-archive-master.tar.xz:644" \
  "rb/keys/ubports-archive-master.tar.xz.asc=core/recovery/keys/ubports-archive-master.tar.xz.asc:644" \
  "system/bin/rb-kexec-boot.sh=core/recovery/rb-kexec-boot.sh:755" "system/bin/rb-launch.sh=core/recovery/rb-launch.sh:755" "rb/own-cmdline.txt=$T/own-cmdline.txt:644" "rb/label.txt=$T/label.txt:644" \
  "system/bin/rb-ui=$UI:755" "system/bin/rb-ui-start.sh=$T/rb-ui-start.sh:755" \
  "system/etc/init/robustboot.rc=core/recovery/robustboot.rc:644" "rb/model.txt=$T/model.txt:644"
python3 tools/host/bootimg.py info "$OUT"
# The bootloader starts nothing whose ramdisk runs past RAMDISK_END_MAX (device.env): blank screen, no adb
if [ -n "${RAMDISK_END_MAX:-}" ]; then
    END=$(python3 -c "import struct,sys; d=open(sys.argv[1],'rb').read(24); print(struct.unpack('<I',d[20:24])[0]+struct.unpack('<I',d[16:20])[0])" "$OUT")
    [ "$END" -le $((RAMDISK_END_MAX)) ] || { echo "ramdisk ends at $(printf 0x%x "$END"), past $RAMDISK_END_MAX: the bootloader will not start it"; rm -f "$OUT"; exit 1; }
    echo "ramdisk ends at $(printf 0x%x "$END") ($(( (RAMDISK_END_MAX - END) / 1024 )) KiB left before $RAMDISK_END_MAX)"
fi
shasum -a 256 "$OUT"
