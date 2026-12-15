#!/usr/bin/env bash
# check-devices.sh: keep the device framework healthy. Run before every commit; CI runs it on every push.
#   1. every devices/<vendor>/<codename> profile loads and has the required keys
#   2. partitions.conf uses known classes, and every identity partition is backed up first
#   3. feature sections are complete (kernel, TWRP) when a device declares them
#   4. all shell scripts parse
#   5. the generic code (core/, tools/, .github/) names no device: device facts belong in devices/
set -uo pipefail
cd "$(dirname "$0")/.."
. tools/lib/device.sh
FAIL=0
bad(){ echo "  FAIL $*"; FAIL=1; }

echo "== device profiles"
for id in $(rb_list_devices); do
  echo "$id"
  # each check in a subshell: rb_die exits, and profiles must not leak variables into each other
  ( rb_load_device "$id" ) || { bad "$id: profile does not load"; continue; }
  (
    rb_load_device "$id"; f=0; b(){ echo "  FAIL $id: $*"; f=1; }
    classes=$(awk '!/^#/ && NF{print $1}' "$DEVICE_DIR/partitions.conf" | sort -u)
    for c in $classes; do case $c in protected|identity|backup-first|skip|linked|keep) ;; *) b "partitions.conf: unknown class '$c'";; esac; done
    for p in $(rb_parts identity); do rb_in_class backup-first "$p" || b "identity partition $p is not in backup-first"; done
    for p in $(rb_parts identity); do rb_in_class skip "$p" && b "identity partition $p must never be skipped"; done
    for p in $(rb_parts protected); do rb_in_class identity "$p" && b "$p is both protected and identity"; done
    if [ -n "${KERNEL_GIT:-}" ]; then
      for k in KERNEL_REV KERNEL_DEFCONFIG KERNEL_TARGET KERNEL_TOOLCHAIN KERNEL_FRAGS_ROM KERNEL_FRAGS_ROBUSTBOOT; do
        eval "[ -n \"\${$k:-}\" ]" || b "kernel section: missing $k"; done
      [ -z "${KERNEL_REFERENCE_CONFIG:-}" ] || [ -f "$DEVICE_DIR/$KERNEL_REFERENCE_CONFIG" ] || b "missing $KERNEL_REFERENCE_CONFIG"
      L=$DEVICE_DIR/kernel/companions.list
      [ ! -f "$L" ] || awk '!/^#/ && NF && !(($1=="repo" && NF==5) || ($1=="link" && NF==3)){print "  FAIL '"$id"': companions.list line " NR ": " $0; e=1} END{exit e}' "$L" || f=1
    fi
    if [ -n "${TWRP_LUNCH:-}" ]; then
      for k in TWRP_BRANCH TWRP_MANIFEST TWRP_PRODUCT_PATH TWRP_OUT_DEVICE; do eval "[ -n \"\${$k:-}\" ]" || b "TWRP section: missing $k"; done
      [ -x "$DEVICE_DIR/twrp/setup-trees.sh" ] || b "TWRP section: twrp/setup-trees.sh missing or not executable"
    fi
    exit $f
  ) || FAIL=1
done

echo "== shell syntax"
while IFS= read -r f; do bash -n "$f" 2>/dev/null || bad "$f does not parse"; done \
  < <(git ls-files '*.sh' 2>/dev/null || find . -name '*.sh' -not -path './.git/*')

echo "== generic code names no device"
# Every device's codename, match names, disk and SoC: none may appear in code outside devices/ (comments and
# workflow input defaults are allowed, they are documentation)
words=$(for id in $(rb_list_devices); do ( rb_load_device "$id" >/dev/null 2>&1
  echo "$DEVICE_CODENAME $DEVICE_MATCH ${DEVICE_SOC:-} ${DISK##*/}" ); done | tr ' ' '\n' | sort -u | grep -v '^$' | paste -sd'|' -)
if [ -n "$words" ]; then
  hits=$(git grep -nIiE "$words" -- core tools .github 2>/dev/null \
         | grep -vE '^[^:]+:[0-9]+:\s*(#|//)' | grep -vE ':[0-9]+:\s*default:' | grep -vE '#.*('"$words"')' )
  [ -z "$hits" ] || { bad "device-specific names in generic code (move them to devices/<id>/):"; echo "$hits" | sed 's/^/    /'; }
fi

[ $FAIL = 0 ] && echo "ALL OK" || { echo "CHECK FAILED"; exit 1; }
