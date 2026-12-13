#!/usr/bin/env bash
# rb-backup.sh: read-only full partition backup of a santoni / Mi8937 phone over adb.
#
# Usage: rb-backup.sh <adb-serial> <output-dir> [--include-userdata]
#
# It needs root adb (a userdebug ROM with "Rooted debugging" on, or TWRP / RobustBoot).
# It only reads from the phone: every partition is copied with `dd if=` and nothing is written.
# Each image is checked against a sha256 computed on the phone before the copy and again after it.
# A mismatch is reported, not hidden; on a live system that usually means the partition is
# being written (modemst*, cache, metadata ...).
set -euo pipefail

SERIAL=${1:?adb serial}
OUT=${2:?output dir}
INCLUDE_USERDATA=${3:-}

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

# Metadata
log "collecting metadata"
"${A[@]}" shell getprop                       > meta/getprop.txt
"${A[@]}" shell cat /proc/cmdline             > meta/cmdline.txt
"${A[@]}" shell 'zcat /proc/config.gz'        > meta/kernel.config 2>/dev/null || true
"${A[@]}" shell 'lpdump --slot=0 /dev/block/by-name/system' > meta/lpdump.txt 2>&1 || true
"${A[@]}" shell mount                         > meta/mounts.txt
"${A[@]}" shell 'cat /proc/partitions'        > meta/proc_partitions.txt 2>&1 || true
"${A[@]}" shell 'for p in /sys/block/mmcblk0/mmcblk0p*; do n=${p##*/}; echo "$n $(grep PARTNAME $p/uevent | cut -d= -f2) start=$(cat $p/start) sectors=$(cat $p/size)"; done' \
  | sort -V > meta/gpt-table.txt
DISK_SECTORS=$("${A[@]}" shell cat /sys/block/mmcblk0/size | tr -d '\r')
echo "$DISK_SECTORS" > meta/disk_sectors.txt

# Raw GPT: the primary (LBA 0-33) and backup (last 33 sectors) headers and entries
log "dumping raw GPT (primary + backup)"
"${A[@]}" exec-out "dd if=/dev/block/mmcblk0 bs=512 count=34 2>/dev/null" > gpt-primary.bin
"${A[@]}" exec-out "dd if=/dev/block/mmcblk0 bs=512 skip=$((DISK_SECTORS-33)) count=33 2>/dev/null" > gpt-backup.bin

# Partition list (by-name), userdata last or skipped
PARTS=()
while IFS= read -r line; do [ -n "$line" ] && PARTS+=("$line"); done \
  < <("${A[@]}" shell 'ls /dev/block/by-name' | tr -d '\r' | grep -vx 'mmcblk0' | sort)
ORDERED=()
# The irreplaceable ones go first
for p in modemst1 modemst2 fsg fsc persist oem devinfo misc config keystore boot recovery; do
  [[ " ${PARTS[*]} " == *" $p "* ]] && ORDERED+=("$p")
done
for p in "${PARTS[@]}"; do
  [[ " ${ORDERED[*]} " == *" $p "* ]] && continue
  [ "$p" = userdata ] && continue
  ORDERED+=("$p")
done
[ "$INCLUDE_USERDATA" = "--include-userdata" ] && ORDERED+=(userdata)

: > SHA256SUMS.new
touch SHA256SUMS MISMATCH.txt
total=${#ORDERED[@]}; i=0
for p in "${ORDERED[@]}"; do
  i=$((i+1))
  dev=/dev/block/by-name/$p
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
