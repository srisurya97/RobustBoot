#!/usr/bin/env bash
# rb-backup.sh: read-only full partition backup (RBF v1, docs/design/BACKUP-FORMAT.md) of any supported phone over adb.
#
# Usage: rb-backup.sh <vendor/codename> <adb-serial> <output-dir> [--include-<partition>]...
#   e.g. rb-backup.sh xiaomi/santoni 1a2b3c4d ~/backups/today
#   Partition order and default skips come from devices/<id>/partitions.conf; --include-userdata adds a skipped one.
#
# It needs root adb (a userdebug ROM with "Rooted debugging" on, or TWRP / RobustBoot).
# It only reads from the phone: every partition is copied with `dd if=` and nothing is written.
# Each image is checked against a sha256 computed on the phone before the copy and again after it.
# A mismatch is reported, not hidden; on a live system that usually means the partition is
# being written (modemst*, cache, metadata ...).
set -euo pipefail

. "$(dirname "$0")/../lib/device.sh"
rb_load_device "${1:?device id <vendor>/<codename>}"
SERIAL=${2:?adb serial}
OUT=${3:?output dir}
shift 3
INCLUDES=" "
for a in "$@"; do case $a in --include-*) INCLUDES="$INCLUDES${a#--include-} ";; *) rb_die "unknown option $a";; esac; done
SYSDISK=${DISK##*/}

A=(adb -s "$SERIAL")
mkdir -p "$OUT/meta"
cd "$OUT"

log() { printf '%s %s\n' "$(date +%H:%M:%S)" "$*" | tee -a backup.log; }
trap 'log "ERROR: command failed at line $LINENO (adb disconnected?). Re-run the same command to resume."' ERR

# Root check
uid=$("${A[@]}" shell id -u | tr -d '\r')
if [ "$uid" != "0" ]; then
  log "adbd is not root; trying 'adb root'"
  "${A[@]}" root >/dev/null; sleep 3; "${A[@]}" wait-for-device
  uid=$("${A[@]}" shell id -u | tr -d '\r')
  [ "$uid" = "0" ] || { log "FATAL: no root adb"; exit 1; }
fi

rb_verify_phone "${A[@]}"
echo "$RB_DEVICE_ID" > meta/device-id.txt

# Metadata
log "collecting metadata"
"${A[@]}" shell getprop                       > meta/getprop.txt
"${A[@]}" shell cat /proc/cmdline             > meta/cmdline.txt
"${A[@]}" shell 'zcat /proc/config.gz'        > meta/kernel.config 2>/dev/null || true
[ -n "${SUPER_METADATA_PART:-}" ] && { "${A[@]}" shell "lpdump --slot=0 $BYNAME/$SUPER_METADATA_PART" > meta/lpdump.txt 2>&1 || true; }
"${A[@]}" shell mount                         > meta/mounts.txt
"${A[@]}" shell df -k /data                    > meta/df.txt  # how full userdata is (for resizing with files kept)
"${A[@]}" shell 'cat /proc/partitions'        > meta/proc_partitions.txt 2>&1 || true
"${A[@]}" shell "for p in /sys/block/$SYSDISK/${SYSDISK}p*; do n=\${p##*/}; echo \"\$n \$(grep PARTNAME \$p/uevent | cut -d= -f2) start=\$(cat \$p/start) sectors=\$(cat \$p/size)\"; done" \
  | sort -V > meta/gpt-table.txt
DISK_SECTORS=$("${A[@]}" shell cat /sys/block/$SYSDISK/size | tr -d '\r')   # sysfs counts 512-byte units on every disk
echo "$DISK_SECTORS" > meta/disk_sectors.txt

# Raw GPT: primary = protective MBR + header + 16 KiB of entries, backup = entries + header at the disk's end.
# With 512-byte sectors that is LBA 0-33 and the last 33 sectors; UFS (4096-byte sectors) needs fewer, larger ones.
GPT_PRI=$(( (2*SECTOR_SIZE + 16384) / 512 )); GPT_BAK=$(( (SECTOR_SIZE + 16384) / 512 ))
log "dumping raw GPT (primary + backup)"
"${A[@]}" exec-out "dd if=$DISK bs=512 count=$GPT_PRI 2>/dev/null" > gpt-primary.bin
"${A[@]}" exec-out "dd if=$DISK bs=512 skip=$((DISK_SECTORS-GPT_BAK)) count=$GPT_BAK 2>/dev/null" > gpt-backup.bin

# Partition list (by-name), userdata last or skipped
PARTS=()
while IFS= read -r line; do [ -n "$line" ] && PARTS+=("$line"); done \
  < <("${A[@]}" shell "ls $BYNAME" | tr -d '\r' | grep -vx "$SYSDISK" | sort)
ORDERED=()
# The irreplaceable ones go first (partitions.conf: backup-first)
for p in $(rb_parts backup-first); do
  [[ " ${PARTS[*]} " == *" $p "* ]] && ORDERED+=("$p")
done
SKIPPED=()
for p in "${PARTS[@]}"; do
  [[ " ${ORDERED[*]} " == *" $p "* ]] && continue
  if rb_in_class skip "$p" && [[ "$INCLUDES" != *" $p "* ]]; then SKIPPED+=("$p"); continue; fi
  ORDERED+=("$p")
done
[ ${#SKIPPED[@]} -eq 0 ] || log "skipped by profile (add --include-<name> to back up): ${SKIPPED[*]}"
# A linked set that is only partly in the backup can't be restored as a working whole: say so
while read -r set; do
  have=0; miss=""
  for p in $set; do if [[ " ${ORDERED[*]} " == *" $p "* ]]; then have=$((have+1)); else miss="$miss $p"; fi; done
  [ "$have" -gt 0 ] && [ -n "$miss" ] && log "NOTE: linked set ($set) is partial, missing:$miss"
done < <(rb_linked_sets)

: > SHA256SUMS.new
touch SHA256SUMS MISMATCH.txt
total=${#ORDERED[@]}; i=0
for p in "${ORDERED[@]}"; do
  i=$((i+1))
  dev=$BYNAME/$p
  size=$("${A[@]}" shell "blockdev --getsize64 $dev" | tr -d '\r')
  # Resume: skip an image that was already verified (its hash is in SHA256SUMS and it still matches)
  prev=$(awk -v f="$p.img" '$2==f{print $1}' SHA256SUMS | tail -1)
  if [ -n "$prev" ] && [ -f "$p.img" ] && [ "$(stat -f %z "$p.img")" = "$size" ] \
     && [ "$(shasum -a 256 "$p.img" | awk '{print $1}')" = "$prev" ]; then
    echo "$prev  $p.img" >> SHA256SUMS.new
    log "[$i/$total] $p  already verified, skipped"
    continue
  fi
  "${A[@]}" shell sync
  before=$("${A[@]}" shell "sha256sum $dev" | awk '{print $1}')
  t0=$(date +%s)
  "${A[@]}" exec-out "dd if=$dev bs=1048576 2>/dev/null" > "$p.img"
  t1=$(date +%s)
  local_sz=$(stat -f %z "$p.img")
  local_sum=$(shasum -a 256 "$p.img" | awk '{print $1}')
  after=$("${A[@]}" shell "sha256sum $dev" | awk '{print $1}')
  status=OK
  [ "$local_sz" = "$size" ] || status="SIZE($local_sz!=$size)"
  if [ "$local_sum" != "$before" ] || [ "$local_sum" != "$after" ]; then
    if [ "$before" != "$after" ]; then status="CHANGED-ON-DEVICE"; else status="${status/OK/}HASH-MISMATCH"; fi
    echo "$p before=$before after=$after local=$local_sum" >> MISMATCH.txt
  fi
  # Only verified images go into the checksum lists; failed ones are in MISMATCH.txt and are retried on resume
  if [ "$status" = OK ]; then
    echo "$local_sum  $p.img" >> SHA256SUMS.new
    echo "$local_sum  $p.img" >> SHA256SUMS
  fi
  log "[$i/$total] $p  $((size/1024)) KiB  $((t1-t0))s  $status"
done

shasum -a 256 gpt-primary.bin gpt-backup.bin >> SHA256SUMS.new
mv SHA256SUMS.new SHA256SUMS
log "done. mismatches: $(wc -l < MISMATCH.txt | tr -d ' ')"
