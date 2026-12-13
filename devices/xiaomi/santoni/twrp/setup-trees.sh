#!/usr/bin/env bash
# santoni: fetch the TWRP device trees into the TWRP source tree (current directory) and apply path fixups.
# Called by .github/workflows/build-twrp.yml after the TeamWin sync; prints "<path> <rev> <date>" per tree.
set -euo pipefail
MI8937_TREE_REF=${MI8937_TREE_REF:-k4.19/android-12.1}
COMMON_TREE_REF=${COMMON_TREE_REF:-android-12.1}
KERNEL_PREBUILT_REF=${KERNEL_PREBUILT_REF:-master}
GH=https://github.com/Mi-Thorium

git clone -q --depth=1 -b "$MI8937_TREE_REF"     $GH/twrp_device_xiaomi_mi8937.git           device/xiaomi/mi8937
git clone -q --depth=1 -b "$COMMON_TREE_REF"     $GH/twrp_device_xiaomi_mithorium-common.git device/xiaomi/mithorium-common
git clone -q --depth=1 -b "$KERNEL_PREBUILT_REF" $GH/twrp_device_xiaomi_kernel-mithorium.git device/xiaomi/kernel-mithorium
# The k4.19 tree refers to "-4.19" paths that only existed on the maintainer's machine
ln -sfn mithorium-common device/xiaomi/mithorium-common-4.19
# BoardConfig uses device/xiaomi/kernel-mithorium-4.19/mi8937/Image.gz-dtb; the prebuilt repo stores it as mi8937_4_19/
mkdir -p device/xiaomi/kernel-mithorium-4.19
ln -sfn ../kernel-mithorium/mi8937_4_19 device/xiaomi/kernel-mithorium-4.19/mi8937

for d in device/xiaomi/mi8937 device/xiaomi/mithorium-common device/xiaomi/kernel-mithorium; do
  echo "$d $(git -C "$d" rev-parse HEAD) $(git -C "$d" log -1 --format=%cs)"
done
