#!/usr/bin/env bash
# Build the msm-4.19 kernel for Mi8937 (santoni) the way the LineageOS 22.2 device tree does.
#
#   PROFILE=rom        config list of the ROM kernel (TARGET_KERNEL_CONFIG); used to verify the toolchain
#   PROFILE=robustboot ROM config list + configs/robustboot.config (Wi-Fi driver kept, recovery extras)
#
# Output: $OUT/arch/arm64/boot/Image.gz-dtb and $OUT/.config, copied to $DIST.
set -euo pipefail
SRC=${SRC:-/work/src}
OUT=${OUT:-/work/out/${PROFILE:-rom}}
DIST=${DIST:-/dist}
PROFILE=${PROFILE:-rom}
JOBS=${JOBS:-$(nproc)}
RB_CONFIGS=${RB_CONFIGS:-/rb/configs}

cd "$SRC/kernel"
if [ "$PROFILE" = robustboot ]; then
# Recovery recipe (Mi-Thorium TARGET_KERNEL_RECOVERY_CONFIG), but WITHOUT no-wlan-driver.config, plus erofs
FRAGS=(
  vendor/common.config
  vendor/feature/compat-vdso.config
  vendor/feature/erofs.config
  vendor/feature/exfat.config
  vendor/feature/ntfs.config
  vendor/msm8937-legacy.config
  vendor/xiaomi/msm8937/common.config
  vendor/xiaomi/msm8937/mi8937.config
  vendor/feature/no-camera-stack.config   # last: fragments apply in order, and mi8937.config re-enables camera options
)
else
# ROM recipe (TARGET_KERNEL_CONFIG of the LineageOS 22.2 device tree)
FRAGS=(
  vendor/common.config
  vendor/feature/android-12.config
  vendor/feature/compat-vdso.config
  vendor/feature/erofs.config   # not in the public BoardConfig, but the ROM kernel has it: /vendor and /odm are erofs
  vendor/feature/exfat.config
  vendor/feature/kprobes.config
  vendor/feature/lmkd.config
  vendor/feature/wireguard.config
  vendor/msm8937-legacy.config
  vendor/xiaomi/msm8937/common.config
  vendor/xiaomi/msm8937/mi8937.config
)
fi

MAKE=(make -j"$JOBS" O="$OUT" ARCH=arm64 LLVM=1
      CROSS_COMPILE=aarch64-linux-gnu- CROSS_COMPILE_ARM32=arm-linux-gnueabi- CROSS_COMPILE_COMPAT=arm-linux-gnueabi-
      KBUILD_BUILD_USER=robustboot KBUILD_BUILD_HOST=robustboot)

mkdir -p "$OUT"
"${MAKE[@]}" vendor/msm8937-perf_defconfig
paths=()
for f in "${FRAGS[@]}"; do
  p=arch/arm64/configs/$f
  if [ -f "$p" ]; then paths+=("$p"); else echo "WARN: missing fragment $f"; fi
done
if [ "$PROFILE" = robustboot ]; then
  paths+=("$RB_CONFIGS/robustboot.config")
fi
scripts/kconfig/merge_config.sh -m -O "$OUT" "$OUT/.config" "${paths[@]}" >/dev/null
"${MAKE[@]}" olddefconfig
"${MAKE[@]}" Image.gz-dtb 2>&1 | tee "$OUT/build.log" | grep -E "error|warning: (unused|.*implicit)|Error|^  (LD|OBJCOPY|GZIP|CAT)  .*(vmlinux|Image)" || true
[ -f "$OUT/arch/arm64/boot/Image.gz-dtb" ] || { echo "BUILD FAILED, see $OUT/build.log"; tail -40 "$OUT/build.log"; exit 1; }

mkdir -p "$DIST/$PROFILE"
cp "$OUT/arch/arm64/boot/Image.gz-dtb" "$OUT/.config" "$OUT/build.log" "$DIST/$PROFILE/"
grep -a -o -m1 "Linux version [^%]*" "$OUT/vmlinux" | head -1 | tee "$DIST/$PROFILE/version.txt" || true
echo "OK: $DIST/$PROFILE/Image.gz-dtb"
