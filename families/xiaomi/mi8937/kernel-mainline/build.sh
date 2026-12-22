#!/usr/bin/env bash
# Build the mainline kernel (experimental). On the host: families/xiaomi/mi8937/kernel-mainline/build.sh
# Source: the Docker volume rb-mainline, /k/linux (our fork, source.env). Result: ../build/kernel-dist/xiaomi/mi8937/mainline
set -euo pipefail
if [ ! -d /k/linux ]; then
  RB=$(cd "$(dirname "$0")/../../../.." && pwd); D="$RB/../build/kernel-dist/xiaomi/mi8937/mainline"; mkdir -p "$D"
  exec docker run --rm -v rb-mainline:/k -v "$RB:/rb:ro" -v "$D:/dist" robustboot-kernel:1 bash /rb/families/xiaomi/mi8937/kernel-mainline/build.sh
fi
H=$(cd "$(dirname "$0")" && pwd); . "$H/source.env"
cd /k/linux; O=/k/out; mkdir -p $O
M=(make -j"$(nproc)" O=$O ARCH=arm64 LLVM=1 KBUILD_BUILD_USER=robustboot KBUILD_BUILD_HOST=robustboot)
"${M[@]}" msm8916_defconfig >/dev/null
scripts/kconfig/merge_config.sh -m -O $O $O/.config "$H/robustboot-mainline.config" >/dev/null
"${M[@]}" olddefconfig >/dev/null; "${M[@]}" mod2noconfig >/dev/null
lost=0
while read -r l; do
  case $l in
    CONFIG_*=*) grep -qxF "$l" $O/.config || { echo "LOST: $l (now: $(grep -E "^(# )?${l%%=*}[ =]" $O/.config || echo unknown))"; lost=1; };;
    "# CONFIG_"*" is not set") n=${l#\# }; n=${n%% *}; ! grep -q "^$n=" $O/.config || { echo "STILL ON: $n"; lost=1; };;
  esac
done < "$H/robustboot-mainline.config"
[ $lost = 0 ] || [ -n "${RB_LOST_OK:-}" ] || exit 1
"${M[@]}" Image.gz $MAINLINE_DTBS > $O/build.log 2>&1 || { grep -E "error|Error" $O/build.log | head -20; tail -5 $O/build.log; exit 1; }
B=$O/arch/arm64/boot
cp $B/Image.gz /dist/Image.gz-dtb; for d in $MAINLINE_DTBS; do cat $B/dts/$d >> /dist/Image.gz-dtb; cp $B/dts/$d /dist/; done
cp $O/.config /dist/; cat $O/include/config/kernel.release | tee /dist/version.txt
python3 -c "
import struct;h=open('$B/Image','rb').read(64);t,s=struct.unpack('<QQ',h[8:24])
print('unpacked %.1f MiB (4.19: 31.9)'%(s/1048576)); assert s<=0x1fe7000,'larger than the 4.19 kernel: may overlap the ramdisk'"
ls -l /dist/Image.gz-dtb | awk '{print $5}'
