#!/usr/bin/env bash
# check-devices.sh: keep the device framework healthy. Run before every commit; CI runs it on every push.
#   1. every devices/<vendor>/<codename> profile loads and has the required keys
#   2. partitions.conf uses known classes, and every identity partition is backed up first
#   3. feature sections are complete (kernel) when a device or its family declares them; status and safety keys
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
    PC=$(rb_file partitions.conf)
    classes=$(awk '!/^#/ && NF{print $1}' "$PC" | sort -u)
    for c in $classes; do case $c in protected|identity|writable|backup-first|skip|linked|keep) ;; *) b "partitions.conf: unknown class '$c'";; esac; done
    for p in $(rb_parts identity); do rb_in_class backup-first "$p" || b "identity partition $p is not in backup-first"; done
    for p in $(rb_parts identity); do rb_in_class skip "$p" && b "identity partition $p must never be skipped"; done
    for p in $(rb_parts protected); do rb_in_class identity "$p" && b "$p is both protected and identity"; done
    # writable names must not contradict the built-in Qualcomm rules (protected and identity win there anyway)
    for p in $(rb_parts writable); do
      awk -v n="$p" '($1 == "protected" || $1 == "identity") { for (i = 2; i <= NF; i++) if ($i == n) f = 1 } END { exit !f }' \
        core/scripts/qcom-partitions.conf && b "$p is writable here but protected/identity in core/scripts/qcom-partitions.conf"
    done
    case ${DEVICE_STATUS:-} in verified|unverified) ;; *) b "DEVICE_STATUS must be verified or unverified";; esac
    # a family's members share product names: then only the device tree tells them apart
    [ -z "${FAMILY_DIR:-}" ] || [ -n "${DEVICE_DT_COMPATIBLE:-}" ] || b "a family member needs DEVICE_DT_COMPATIBLE"
    for k in BOOT_PAGESIZE BOOT_KERNEL_ADDR BOOT_RAMDISK_ADDR BOOT_TAGS_ADDR BOOT_CMDLINE INPUT_TOUCH_NAME STORAGE_SD; do
      eval "[ -n \"\${$k:-}\" ]" || b "image keys: missing $k (tools/host/make-image.sh needs it)"; done
    [ $(( ${#BOOT_CMDLINE} + 13 )) -le 511 ] || b "BOOT_CMDLINE is too long for 511 characters with the boot marker"
    if [ -n "${KERNEL_GIT:-}" ]; then
      for k in KERNEL_REV KERNEL_DEFCONFIG KERNEL_TARGET KERNEL_TOOLCHAIN KERNEL_FRAGS_ROM KERNEL_FRAGS_ROBUSTBOOT; do
        eval "[ -n \"\${$k:-}\" ]" || b "kernel section: missing $k"; done
      [ -z "${KERNEL_REFERENCE_CONFIG:-}" ] || [ -n "$(rb_file "$KERNEL_REFERENCE_CONFIG")" ] || b "missing $KERNEL_REFERENCE_CONFIG"
      L=$(rb_file kernel/companions.list)
      [ -z "$L" ] || awk '!/^#/ && NF && !(($1=="repo" && NF==5) || ($1=="link" && NF==3)){print "  FAIL '"$id"': companions.list line " NR ": " $0; e=1} END{exit e}' "$L" || f=1
    fi
    for t in twrp recovery; do [ ! -e "$DEVICE_DIR/$t" ] || b "$t/: TWRP is gone; files for RobustBoot's ramdisk go in rootfs/"; done
    exit $f
  ) || FAIL=1
done

echo "== families"
for fe in families/*/*/family.env; do
  [ -f "$fe" ] || continue
  fid=${fe#families/}; fid=${fid%/family.env}
  grep -q "^RB_FAMILY_ID=$fid\$" "$fe" || bad "$fe: RB_FAMILY_ID must be $fid"
  grep -rlqs "^RB_FAMILY=$fid\$" devices/*/*/device.env || bad "family $fid has no member device"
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
  hits=$(git grep -nIiwE "$words" -- core tools .github 2>/dev/null \
         | grep -vE '^[^:]+:[0-9]+:\s*(#|//)' | grep -vE ':[0-9]+:\s*default:' | grep -vE '#.*('"$words"')' )
  [ -z "$hits" ] || { bad "device-specific names in generic code (move them to devices/<id>/):"; echo "$hits" | sed 's/^/    /'; }
fi

echo "== documents"
# Every document is in docs/README.md, and every "docs/<...>.md" named anywhere exists
while IFS= read -r f; do grep -qF "(${f#docs/})" docs/README.md || bad "$f is not listed in docs/README.md"; done \
  < <(find docs -name '*.md' ! -path docs/README.md)
while IFS=: read -r f d; do [ -f "$d" ] || bad "$f names $d, which does not exist"; done \
  < <(grep -rIoE --exclude-dir=.git '(^|[^A-Za-z0-9_/.-])docs/[A-Za-z0-9_/-]+\.md' . | sed -E 's/:[^:]?docs/:docs/' | sort -u)
while IFS=: read -r f l; do l=${l#](}; l=${l%)}; case $l in http*|/*) continue ;; esac
  [ -e "$(dirname "$f")/${l%%#*}" ] || bad "$f links to $l, which does not exist"; done \
  < <(grep -rIoE --include='*.md' --exclude-dir=.git '\]\([^)# ]+\.md[^) ]*\)' . | sort -u)

[ $FAIL = 0 ] && echo "ALL OK" || { echo "CHECK FAILED"; exit 1; }
