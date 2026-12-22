#!/usr/bin/env bash
# A RobustBoot image with the mainline kernel, for `fastboot boot` only (never flashed): image.sh <RobustBoot image> <out> [label]
# Same ramdisk; the kernel and the command line are exchanged.
set -euo pipefail
RB=$(cd "$(dirname "$0")/../../../.." && pwd); D="$RB/../build/kernel-dist/xiaomi/mi8937/mainline"
# clk/pd/regulator_ignore_unused: the bootloader's picture needs clocks and supplies that no driver here holds
# deferred_probe_timeout: some nodes name suppliers this kernel has no driver for; the default waits 10 s for them
CL="androidboot.hardware=qcom androidboot.bootdevice=7824900.sdhci androidboot.usbconfigfs=true loop.max_part=7"
CL="$CL printk.devkmsg=on androidboot.mode=recovery androidboot.boot_devices=soc/7824900.sdhci androidboot.super_partition=system"
CL="$CL console=tty0 clk_ignore_unused pd_ignore_unused regulator_ignore_unused deferred_probe_timeout=1 oops=panic panic=10 loglevel=${RB_LOGLEVEL:-4}"
# /data read-only until writing through our dm-default-key is proven; for tests: RB_UNLOCK=manual (not by itself), rw
BOOTIMG_CMDLINE="$CL rb.unlock=${RB_UNLOCK:-ro}" BOOTIMG_NAME="${3:-mainline}" python3 "$RB/tools/host/bootimg.py" swap-kernel "$1" "$D/Image.gz-dtb" "$2"
