#!/usr/bin/env bash
# Host entry point for kernel work.
#   tools/kernel/run.sh <vendor/codename> sync              fetch sources (pinned as in device.env)
#   tools/kernel/run.sh <vendor/codename> build [rom|robustboot]
#   tools/kernel/run.sh <vendor/codename> diff  [rom|robustboot]   compare .config with the device's reference config
# Sources live in a per-device Docker volume (case-sensitive); results go to $RB_DIST (default ../build/kernel-dist).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../lib/device.sh"
rb_load_device "${1:?vendor/codename}"
CMD=${2:?sync|build|diff}; PROFILE=${3:-rom}
RB_DIST=${RB_DIST:-$RB_ROOT/../build/kernel-dist}
# One kernel per family (all members' device trees in it): sources and results are keyed by the family when there is one
KID=${RB_FAMILY:-$RB_DEVICE_ID}
VOL=rb-kernel-src-$(echo "$KID" | tr / -)
REF=$(rb_file "${KERNEL_REFERENCE_CONFIG:-none}"); REF=/rb${REF#$RB_ROOT}
IMAGE=robustboot-kernel:1
docker image inspect "$IMAGE" >/dev/null 2>&1 || docker build -t "$IMAGE" "$HERE"
mkdir -p "$RB_DIST"
RUN=(docker run --rm -v "$VOL:/work" -v "$RB_ROOT:/rb:ro" -v "$RB_DIST:/dist"
     -e DEVICE="$RB_DEVICE_ID" -e PROFILE="$PROFILE" -e RB_ROOT=/rb
     -e KERNEL_REV="${KERNEL_REV_OVERRIDE:-$KERNEL_REV}" -e PIN_DATE="${PIN_DATE:-}" "$IMAGE")
case $CMD in
  sync)  "${RUN[@]}" bash /rb/tools/kernel/sync.sh;;
  build) "${RUN[@]}" bash /rb/tools/kernel/build.sh;;
  diff)  rb_need KERNEL_REFERENCE_CONFIG
         "${RUN[@]}" bash -c "cd /work/src/kernel && scripts/diffconfig $REF /work/out/$PROFILE/.config";;
  *) rb_die "unknown command $CMD";;
esac
