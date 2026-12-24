#!/usr/bin/env bash
# image.sh <RobustBoot image> <out>: the small system on the whole-phone kernel. busybox and adbd come out of the RobustBoot image.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd); RB=$(cd "$H/../../../.." && pwd); . "$H/../kernel-mainline/source.env"; . "$H/../family.env"
D=$RB/../build/kernel-dist/xiaomi/mi8937/santoni-$MAINLINE_VERSION; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
OUT=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
python3 "$RB/tools/host/bootimg.py" unpack "$1" "$T/u" >/dev/null
mkdir -p "$T/s" "$T/r"; ( cd "$T/s" && gunzip -c "$T/u/ramdisk" | cpio -idm 2>/dev/null )
cd "$T/r"; mkdir -p rb/bin system/bin sbin etc dev proc sys config run tmp lib firmware mnt
for b in busybox adbd kexec wpa_supplicant wpa_cli; do cp "$T/s/rb/bin/$b" rb/bin/; done
for l in "$T"/s/system/bin/*; do [ -L "$l" ] || continue; case $(readlink "$l") in *busybox) ln -s /rb/bin/busybox "system/bin/$(basename "$l")" ;; esac; done
ln -sf /rb/bin/busybox system/bin/sh; ln -s /rb/bin/busybox init; ln -s /rb/bin/busybox sbin/modprobe; ln -s /rb/bin/busybox sbin/mdev; ln -s /system/bin bin
for b in kexec wpa_supplicant wpa_cli; do ln -sf /rb/bin/$b system/bin/$b; done
cp -R "$H/rootfs/." .; tar -xf "$D/modules.tar"
BOOTIMG_NAME="santoni 7.4" BOOTIMG_CMDLINE="console=tty0 fbcon=font:TER16x32 loglevel=7 androidboot.hardware=qcom androidboot.bootdevice=7824900.sdhci printk.devkmsg=on audit=0 clk_ignore_unused pd_ignore_unused watchdog.open_timeout=60 ${SANTONI_CMDLINE:-}" \
    python3 "$RB/tools/host/bootimg.py" create "$OUT" "$D/Image.gz-dtb" "$T/r" "$BOOT_PAGESIZE" "$BOOT_KERNEL_ADDR" "$BOOT_RAMDISK_ADDR" "$BOOT_TAGS_ADDR"
ls -l "$OUT" | awk '{print $5}'
