#!/usr/bin/env bash
# Fetch the Mi-Thorium msm-4.19 kernel and its companion repos (the layout of Mi-Thorium/kernel_manifest,
# branch mithorium-4.19) into $SRC. It must run on a case-sensitive filesystem (a Docker volume, not a macOS bind mount).
#
#   KERNEL_REV  kernel commit (default: the commit running in the LineageOS 22.2 ROM on the device)
#   PIN_DATE    companion repos are checked out at their last commit before this date
#               (default: the ROM's build date). Set PIN_DATE=HEAD to use branch heads.
set -euo pipefail
SRC=${SRC:-/work/src}
KERNEL_REV=${KERNEL_REV:-e21abb839f274e9bb1d3b006d335597be965591e}
PIN_DATE=${PIN_DATE:-2025-03-29T07:08:13Z}
GH=https://github.com/Mi-Thorium

mkdir -p "$SRC"; cd "$SRC"

# Kernel: fetch exactly one commit (shallow)
if [ ! -d kernel/.git ]; then
  git init -q kernel
  git -C kernel remote add origin "$GH/kernel_msm-4.19.git"
fi
git -C kernel fetch -q --depth 1 origin "$KERNEL_REV"
git -C kernel checkout -q --force FETCH_HEAD
echo "kernel_msm-4.19 @ $(git -C kernel rev-parse --short=12 HEAD)  $(git -C kernel log -1 --format=%cs)"
# The manifest's <linkfile src="drivers" dest="drivers"/>: techpack repos contain relative symlinks such as
# include/soc/internal.h -> ../../../../drivers/base/regmap/internal.h, which resolve from $SRC/module/<repo>/
# up to $SRC, so $SRC/drivers has to point into the kernel tree.
ln -sfn kernel/drivers "$SRC/drivers"

# Companions: path repo branch link-destination (inside the kernel tree)
while read -r path repo branch dest; do
  [ -z "$path" ] && continue
  if [ ! -d "$path/.git" ]; then
    git clone -q --filter=blob:none --no-checkout -b "$branch" "$GH/$repo.git" "$path"
  else
    git -C "$path" fetch -q origin "$branch"
  fi
  if [ "$PIN_DATE" = HEAD ]; then rev=$(git -C "$path" rev-parse "origin/$branch")
  else rev=$(git -C "$path" rev-list -1 --before="$PIN_DATE" "origin/$branch"); fi
  git -C "$path" checkout -q --force "$rev"
  echo "$repo @ $(git -C "$path" rev-parse --short=12 HEAD)  $(git -C "$path" log -1 --format=%cs)"
  rm -rf "kernel/$dest"; mkdir -p "$(dirname "kernel/$dest")"
  ln -sfn "$SRC/$path" "kernel/$dest"
done <<'EOF'
dts/vendor-legacy        kernel_devicetree_msm-4.19        dts/master                                   arch/arm64/boot/dts/vendor-legacy
dts/xiaomi-msm8937       kernel_devicetree_xiaomi-msm8937  dts/mi8937/4.19/master                       arch/arm64/boot/dts/xiaomi-msm8937
dts/xiaomi-sdm439        kernel_devicetree_xiaomi-sdm439   dts/mi439/4.19/master                        arch/arm64/boot/dts/xiaomi-sdm439
module/xiaomi-msm8937    kernel_techpack_xiaomi-msm8937    techpack/mi8937/4.19/master                  techpack/xiaomi-msm8937
module/xiaomi-sdm439     kernel_techpack_xiaomi-sdm439     techpack/mi439/4.19/master                   techpack/xiaomi-sdm439
module/audio-legacy      kernel_techpack_audio-legacy      audio/4.19/mithorium/master                  techpack/audio-legacy
module/camera-legacy     kernel_techpack_camera-legacy     camera/LA.UM.8.6.r1-05300-89xx.0/4.19/mithorium  techpack/camera-legacy
module/camera-legacy-m   kernel_techpack_camera-legacy     camera/LA.UM.5.3-10610-89xx.0/4.19/mithorium     techpack/camera-legacy-m
module/prima             vendor_qcom_opensource_wlan_prima wlan/LA.UM.9.6.4/mithorium/master            drivers/staging/prima
EOF
