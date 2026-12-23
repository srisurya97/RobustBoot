#!/usr/bin/env bash
# RobustBoot from this checkout with the kernel you choose: screens, scripts and image (the kernel itself is built
# beforehand: tools/kernel/run.sh, or the family's kernel-mainline/build.sh).
#   tools/host/build.sh <4.19|mainline> [vendor/family]      -> ../build/family/robustboot-<family>-<kernel>-dev.img
# Start the result with `fastboot boot`. A mainline image is never flashed.
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -ge 1 ] || { sed -n 2,6p "$0"; exit 2; }
K=$1 F=${2:-$(cd families && ls -d */*/family.env | sed 's,/family.env,,')}   # one family: no need to name it
[ -f "families/$F/family.env" ] || { echo "which family? $F"; exit 1; }
B=$(cd ../build && pwd); V=$(cat VERSION)
M=$(sed -n 's/^RB_TOOLS_MARCH=//p' "families/$F/family.env" | tr -d '"')
docker run --rm -v rb-tools-work:/work -v "$PWD:/rb:ro" -v "$B/rb-ui-out:/out" -e OUT=/out -e RB_TOOLS_MARCH="$M" \
    -e RB_VERSION="$V" -e RB_BUILD="$(git rev-parse --short HEAD)$(git diff --quiet HEAD || echo +), $(date +%F)" \
    "${RBT_IMAGE:-robustboot-rbtools:1}" bash /rb/core/rb-ui/build.sh > "$B/rb-ui-build.log" 2>&1 ||
    { tail -30 "$B/rb-ui-build.log"; exit 1; }
tools/check-devices.sh > "$B/check-devices.log" 2>&1 || { tail -20 "$B/check-devices.log"; exit 1; }
O=$B/family/robustboot-${F##*/}-$K-dev.img
tools/host/make-image.sh "$F" "$K" "$B/rb-ui-out/rb-ui" "$B/rb-ui-preview" "$O"
echo "== $O"
