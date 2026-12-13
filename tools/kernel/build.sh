#!/usr/bin/env bash
# Build a device's kernel (inside the build container; run via tools/kernel/run.sh).
#
#   DEVICE=vendor/codename
#   PROFILE=rom        the ROM's own recipe (KERNEL_FRAGS_ROM): proves the toolchain reproduces the phone's kernel
#   PROFILE=robustboot KERNEL_FRAGS_ROBUSTBOOT + core/kernel/robustboot-common.config + the device's robustboot-device.config
#
# Output: $DIST/<vendor>/<codename>/<profile>/{<KERNEL_TARGET>,.config,build.log,version.txt}
set -euo pipefail
. "$(dirname "$0")/../lib/device.sh"
rb_load_device "${DEVICE:?DEVICE=vendor/codename}"
rb_need KERNEL_DEFCONFIG KERNEL_TARGET KERNEL_TOOLCHAIN
PROFILE=${PROFILE:-rom}
SRC=${SRC:-/work/src}
OUT=${OUT:-/work/out/$PROFILE}
DIST=${DIST:-/dist}/$RB_DEVICE_ID/$PROFILE
JOBS=${JOBS:-$(nproc)}

case $PROFILE in
  rom)        rb_need KERNEL_FRAGS_ROM;        FRAGS=$KERNEL_FRAGS_ROM;;
  robustboot) rb_need KERNEL_FRAGS_ROBUSTBOOT; FRAGS=$KERNEL_FRAGS_ROBUSTBOOT;;
  *) rb_die "PROFILE must be rom or robustboot";;
esac

cd "$SRC/kernel"
# shellcheck disable=SC2206  # KERNEL_TOOLCHAIN is a list of make variables
MAKE=(make -j"$JOBS" O="$OUT" ARCH="$ARCH" $KERNEL_TOOLCHAIN KBUILD_BUILD_USER=robustboot KBUILD_BUILD_HOST=robustboot)

mkdir -p "$OUT"
"${MAKE[@]}" "$KERNEL_DEFCONFIG"
paths=()
for f in $FRAGS; do
  p=arch/$ARCH/configs/$f
  if [ -f "$p" ]; then paths+=("$p"); else echo "WARN: missing fragment $f"; fi
done
if [ "$PROFILE" = robustboot ]; then
  # Fragments apply in order and the last one wins: generic RobustBoot needs, then the device's final word
  paths+=("$RB_ROOT/core/kernel/robustboot-common.config")
  [ -f "$DEVICE_DIR/kernel/robustboot-device.config" ] && paths+=("$DEVICE_DIR/kernel/robustboot-device.config")
fi
scripts/kconfig/merge_config.sh -m -O "$OUT" "$OUT/.config" "${paths[@]}" >/dev/null
"${MAKE[@]}" olddefconfig
"${MAKE[@]}" "$KERNEL_TARGET" 2>&1 | tee "$OUT/build.log" | grep -E "error|warning: (unused|.*implicit)|Error|^  (LD|OBJCOPY|GZIP|CAT)  .*(vmlinux|Image)" || true
IMG=$OUT/arch/$ARCH/boot/$KERNEL_TARGET
[ -f "$IMG" ] || { echo "BUILD FAILED, see $OUT/build.log"; tail -40 "$OUT/build.log"; exit 1; }

mkdir -p "$DIST"
cp "$IMG" "$OUT/.config" "$OUT/build.log" "$DIST/"
grep -a -o -m1 "Linux version [^%]*" "$OUT/vmlinux" | head -1 | tee "$DIST/version.txt" || true
echo "OK: $DIST/$KERNEL_TARGET"
