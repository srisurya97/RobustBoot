#!/usr/bin/env bash
# The whole-phone kernel for santoni: build.sh  -> ../build/kernel-dist/xiaomi/mi8937/santoni-<version>/{Image.gz-dtb,modules.tar}
set -euo pipefail
. "$(dirname "$0")/../kernel-mainline/source.env"
if [ ! -d /k ]; then
  H=$(cd "$(dirname "$0")/.." && pwd); D=$(cd "$H/../../.." && pwd)/../build/kernel-dist/xiaomi/mi8937/santoni-$MAINLINE_VERSION; mkdir -p "$D"
  exec docker run --rm -v "${RB_MAINLINE_VOLUME:-rb-mainline}:/k" -v "$H:/fam:ro" -v "$D:/dist" "$MAINLINE_IMAGE" bash /fam/kernel-santoni/build.sh
fi
git config --global --add safe.directory '*'
S=/k/linux-$MAINLINE_VERSION; O=/k/out-$MAINLINE_VERSION-santoni; mkdir -p $O; cd $S
echo "source: $(git rev-parse --short=12 HEAD)$(git diff --quiet HEAD || echo ' + changes')"
C="santoni_defconfig pmos.config santoni.config"
for c in $C; do cmp $S/arch/arm64/configs/$c /fam/kernel-santoni/$c || { echo "$c differs from the source's: copy the newer one over"; exit 1; }; done
M=(make -j"$(nproc)" O=$O ARCH=arm64 LLVM=1 KBUILD_BUILD_USER=robustboot KBUILD_BUILD_HOST=robustboot)
"${M[@]}" $C >/dev/null 2>&1
lost=0; while read -r l; do case $l in
  CONFIG_*) grep -qxF "$l" $O/.config || { echo "LOST: $l"; lost=1; } ;; esac; done < arch/arm64/configs/santoni.config
[ $lost = 0 ] || exit 1
"${M[@]}" Image.gz modules qcom/msm8940-xiaomi-santoni.dtb > $O/build.log 2>&1 || { grep -E "error|Error" $O/build.log | head -20; exit 1; }
rm -rf $O/mods; "${M[@]}" modules_install INSTALL_MOD_PATH=$O/mods INSTALL_MOD_STRIP=1 > $O/install.log 2>&1
R=$(cat $O/include/config/kernel.release)
rm -f $O/mods/lib/modules/$R/build; depmod -b $O/mods "$R"
tar -C $O/mods -cf /dist/modules.tar lib
cat $O/arch/arm64/boot/Image.gz $O/arch/arm64/boot/dts/qcom/msm8940-xiaomi-santoni.dtb > /dist/Image.gz-dtb
cp $O/.config /dist/; echo "$R" | tee /dist/version.txt; du -h /dist/*; grep -E "warning:" $O/build.log | grep -v "unmet\|vmlinux" | head -5 || true
