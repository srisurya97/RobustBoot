#!/usr/bin/env bash
# Build the mainline kernel (experimental). On the host: families/xiaomi/mi8937/kernel-mainline/build.sh
# Source: the Docker volume rb-mainline, /k/linux-<version> (our fork, source.env); result:
# ../build/kernel-dist/xiaomi/mi8937/mainline-<version>. RB_TRIAL=<name>: /k/linux-<version>-<name> instead, with an output
# and a result folder of its own, so that a trial never ends up in the usual image (image.sh takes RB_TRIAL too). Nothing is shared with the 4.19 build but the base image.
set -euo pipefail
. "$(dirname "$0")/source.env"
X=${RB_TRIAL:+-$RB_TRIAL}
if [ ! -d /k ]; then
  RB=$(cd "$(dirname "$0")/../../../.." && pwd); D="$RB/../build/kernel-dist/xiaomi/mi8937/mainline-$MAINLINE_VERSION$X"; mkdir -p "$D"
  docker image inspect "$MAINLINE_IMAGE" >/dev/null 2>&1 || docker build -t "$MAINLINE_IMAGE" - < "$(dirname "$0")/Dockerfile"
  exec docker run --rm -e RB_TRIAL="${RB_TRIAL:-}" -v "${RB_MAINLINE_VOLUME:-rb-mainline}:/k" -v "$RB:/rb:ro" -v "$D:/dist" "$MAINLINE_IMAGE" bash /rb/families/xiaomi/mi8937/kernel-mainline/build.sh
fi
H=$(cd "$(dirname "$0")" && pwd)
S=/k/linux-$MAINLINE_VERSION$X; O=/k/out-$MAINLINE_VERSION$X; mkdir -p $O
# a new copy: the very commit this RobustBoot names, also when the branch has moved on since
[ -d $S ] || [ -n "$X" ] || { git clone -q --depth 50 -b "$MAINLINE_BRANCH" "$MAINLINE_GIT" $S
                              git -C $S fetch -q --depth 1 origin "$MAINLINE_REV" && git -C $S checkout -q "$MAINLINE_REV"; }
cd $S
[ "$(git rev-parse HEAD)" = "$MAINLINE_REV" ] || echo "note: building $(git rev-parse --short=12 HEAD), source.env names ${MAINLINE_REV:0:12}"
M=(make -j"$(nproc)" O=$O ARCH=arm64 LLVM=1 KBUILD_BUILD_USER=robustboot KBUILD_BUILD_HOST=robustboot)
cp "$H/base.config" $O/.config   # a whole configuration, as `make savedefconfig` writes it
sed -E 's/^[[:space:]]*#.*//' "$H/bootconfig" | sed '/^$/d' > $O/robustboot.bootconfig
echo "CONFIG_BOOT_CONFIG_EMBED_FILE=\"$O/robustboot.bootconfig\"" > $O/bootconfig.config
T=""; [ -z "$X" ] || [ ! -f "$H/trial$X.config" ] || T=$H/trial$X.config   # what the trial switches on
scripts/kconfig/merge_config.sh -m -O $O $O/.config "$H/robustboot-mainline.config" $T $O/bootconfig.config >/dev/null
"${M[@]}" olddefconfig >/dev/null; "${M[@]}" mod2noconfig >/dev/null
( cd $S; sed -nE 's/^\s*(menu)?config\s+([A-Za-z0-9_]+).*/\2/p' $MAINLINE_CHIP_LISTS ) | sort -u |
  grep -vxF "$(tr ' ' '\n' <<< "$MAINLINE_CHIP_KEEP")" | sed 's/.*/# CONFIG_& is not set/' > $O/chips-off
scripts/kconfig/merge_config.sh -m -O $O $O/.config $O/chips-off >/dev/null
"${M[@]}" olddefconfig >/dev/null
lost=0
while read -r l; do
  case $l in
    CONFIG_*=*) grep -qxF "$l" $O/.config || { echo "LOST: $l (now: $(grep -E "^(# )?${l%%=*}[ =]" $O/.config || echo unknown))"; lost=1; };;
    "# CONFIG_"*" is not set") n=${l#\# }; n=${n%% *}; ! grep -q "^$n=" $O/.config || { echo "STILL ON: $n"; lost=1; };;
  esac
done < <(cat "$H/robustboot-mainline.config" $T)
[ $lost = 0 ] || [ -n "${RB_LOST_OK:-}" ] || exit 1
"${M[@]}" Image.gz $MAINLINE_DTBS > $O/build.log 2>&1 || { grep -E "error|Error" $O/build.log | head -20; tail -5 $O/build.log; exit 1; }
B=$O/arch/arm64/boot
cp $B/Image.gz /dist/Image.gz-dtb; for d in $MAINLINE_DTBS; do cat $B/dts/$d >> /dist/Image.gz-dtb; cp $B/dts/$d /dist/; done
cp $O/.config /dist/; cat $O/include/config/kernel.release | tee /dist/version.txt
python3 -c "
import struct;h=open('$B/Image','rb').read(64);t,s=struct.unpack('<QQ',h[8:24])
print('unpacked %.1f MiB (4.19: 31.9)'%(s/1048576)); assert s<=0x1fe7000,'larger than the 4.19 kernel: may overlap the ramdisk'"
ls -l /dist/Image.gz-dtb | awk '{print $5}'
