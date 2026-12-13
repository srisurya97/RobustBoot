#!/usr/bin/env bash
# Fetch a device's kernel and companion repos into $SRC (inside the build container; run via tools/kernel/run.sh).
# Needs a case-sensitive filesystem (a Docker volume, not a macOS bind mount).
#
#   DEVICE      vendor/codename (devices/<DEVICE>/device.env: KERNEL_GIT, KERNEL_REV, KERNEL_PIN_DATE)
#   KERNEL_REV  override the profile's kernel commit
#   PIN_DATE    companions at their last commit before this date (default KERNEL_PIN_DATE); HEAD = branch heads
set -euo pipefail
. "$(dirname "$0")/../lib/device.sh"
rb_load_device "${DEVICE:?DEVICE=vendor/codename}"
rb_need KERNEL_GIT KERNEL_REV
SRC=${SRC:-/work/src}
PIN_DATE=${PIN_DATE:-${KERNEL_PIN_DATE:-HEAD}}
LIST=$DEVICE_DIR/kernel/companions.list

mkdir -p "$SRC"; cd "$SRC"

# Kernel: fetch exactly one commit (shallow)
if [ ! -d kernel/.git ]; then git init -q kernel; git -C kernel remote add origin "$KERNEL_GIT"; fi
git -C kernel remote set-url origin "$KERNEL_GIT"
git -C kernel fetch -q --depth 1 origin "$KERNEL_REV"
git -C kernel checkout -q --force FETCH_HEAD
echo "kernel @ $(git -C kernel rev-parse --short=12 HEAD)  $(git -C kernel log -1 --format=%cs)"

[ -f "$LIST" ] || { echo "no $LIST: kernel has no companion repos"; exit 0; }
while read -r kind a b c d; do
  case $kind in
    ''|'#'*) continue;;
    link) ln -sfn "$b" "$SRC/$a";;
    repo) path=$a url=$b branch=$c dest=$d
      if [ ! -d "$path/.git" ]; then git clone -q --filter=blob:none --no-checkout -b "$branch" "$url" "$path"
      else git -C "$path" fetch -q origin "$branch"; fi
      if [ "$PIN_DATE" = HEAD ]; then rev=$(git -C "$path" rev-parse "origin/$branch")
      else rev=$(git -C "$path" rev-list -1 --before="$PIN_DATE" "origin/$branch"); fi
      git -C "$path" checkout -q --force "$rev"
      echo "$(basename "$url" .git) @ $(git -C "$path" rev-parse --short=12 HEAD)  $(git -C "$path" log -1 --format=%cs)"
      rm -rf "kernel/$dest"; mkdir -p "$(dirname "kernel/$dest")"
      ln -sfn "$SRC/$path" "kernel/$dest";;
    *) echo "companions.list: unknown line kind '$kind'" >&2; exit 1;;
  esac
done < "$LIST"
