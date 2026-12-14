#!/usr/bin/env bash
# Render rb-ui screens to PNGs on the computer, with a device's real profile and partition table.
#   tools/ui/preview.sh <vendor/codename> <backup-dir with meta/gpt-table.txt> [out-dir]
# Values that only exist on a live phone (battery, clock, Wi-Fi) are marked demo_* in the model.
set -euo pipefail
. "$(dirname "$0")/../lib/device.sh"
rb_load_device "${1:?vendor/codename}"
BK=${2:?backup dir}; OUTDIR=${3:-$RB_ROOT/../build/rb-ui-preview/$RB_DEVICE_ID}
[ -f "$BK/meta/gpt-table.txt" ] || rb_die "$BK/meta/gpt-table.txt not found"
mkdir -p "$OUTDIR"; rm -f "$OUTDIR"/*.png
MODEL=$OUTDIR/model.txt
cls(){ if rb_in_class protected "$1"; then echo protected; elif rb_in_class identity "$1"; then echo identity;
       elif rb_in_class skip "$1"; then echo skip; else echo normal; fi; }
KVER=$(sed -n 's/^Linux version \([^ ]*\).*/\1/p' "$RB_ROOT/../build/kernel-dist/$RB_DEVICE_ID/robustboot/version.txt" 2>/dev/null || true)
OS=$(sed -n 's/^\[ro.lineage.build.version\]: \[\(.*\)\]/LineageOS \1/p' "$BK/meta/getprop.txt" 2>/dev/null | head -1)
{
  echo "# rb-ui model for $RB_DEVICE_ID (preview: values marked demo are invented)"
  echo "device_name=$DEVICE_NAME"; echo "codename=$DEVICE_CODENAME"; echo "kernel=${KVER:-$KERNEL_VERSION}"
  echo "guard=on"; echo "boot_from=Running from boot (RAM test)"
  echo "last_backup=Backup $(basename "$BK" | cut -c1-10) verified"
  echo "os_name=${OS:-Android}"; echo "recovery_name=TWRP (recovery partition)"
  echo "today=$(date +%F)"
  echo "dest_info=SD card: 21.4 GiB free (demo). Internal storage is /data/media: usable once /data is unlocked."
  echo "battery=78"; echo "time=14:32"                                                  # demo
  # adb as the phone would report it (live on the phone; demo here): USB on, wireless on, two computers
  echo "adb_usb=connected"; echo "adb_tcp_port=5555"; echo "adb_secure=0"; echo "adb_port=5555"
  echo "wifi_ip=192.168.1.11"; echo "adb_peer=192.168.1.20:50412"; echo "adb_peer=192.168.1.34:41877"   # demo
  echo "adb_blocked=192.168.1.52"                                                       # demo
  echo "usb_ip=10.15.19.1"; echo "boot_store=3 stored, LineageOS active"; echo "pstore=Last boot's log saved"
  echo "demo_done=6"; echo "byname=$BYNAME"; echo "timezone=$(date +%Z)"
  echo "boot_kernel=$(sed -n 's/^\[ro.kernel.version\]: \[\(.*\)\]/\1/p' "$BK/meta/getprop.txt" 2>/dev/null | head -1)"
  echo "bootimg=${OS:-Android}|from the backup of $(basename "$BK" | cut -c1-10)|active"          # demo
  echo "bootimg=Sailfish test|hybris kernel, 22 MiB|stored"                                     # demo
  echo "bootimg=RobustBoot|this environment, 31 MiB|stored"                                     # demo
  # the partition sheet's example (cache): device from the backup's GPT table, filesystem from its image's superblock
  CDEV=$(awk '$2=="cache"{print $1}' "$BK/meta/gpt-table.txt")
  CFS=$(python3 -c 'import sys
b=open(sys.argv[1],"rb").read(2048)
print("ext4" if b[1080:1082]==bytes([0x53,0xEF]) else "f2fs" if b[1024:1028]==bytes([0x10,0x20,0xF5,0xF2]) else "")' "$BK/cache.img" 2>/dev/null || true)
  [ -n "$CDEV" ] && echo "fs_cache=/dev/block/$CDEV|$CFS|"
  echo "demo_klog=(on the phone: the newest kernel messages, read live)"
  # partitions in backup order: backup-first, the rest, skipped last
  awk '{split($4,a,"="); print $2, a[2]*512}' "$BK/meta/gpt-table.txt" > "$OUTDIR/.parts"
  for p in $(rb_parts backup-first); do awk -v n="$p" '$1==n' "$OUTDIR/.parts"; done > "$OUTDIR/.ordered"
  awk 'NR==FNR{seen[$1]=1; next} !seen[$1]' "$OUTDIR/.ordered" "$OUTDIR/.parts" >> "$OUTDIR/.ordered"
  while read -r n b; do c=$(cls "$n"); [ "$c" = skip ] || echo "part=$n $b $c"; done < "$OUTDIR/.ordered"
  while read -r n b; do c=$(cls "$n"); [ "$c" = skip ] && echo "part=$n $b $c"; done < "$OUTDIR/.ordered"
} > "$MODEL"
rm -f "$OUTDIR/.parts" "$OUTDIR/.ordered"
# Snapshots, newest first: snapshot=<id>|<where>|<bytes of ordinary partitions>|<ordinary count>|<state>|<critical+protected count>
# The backup dir given is real (on this computer); the SD-card copy and the older internal one are demo.
read -r NN NB NA < <(awk -F'[= ]' '$1=="part"{ if($4=="normal"){n++; b+=$3} else if($4!="skip") a++ } END{print n+0, b+0, a+0}' "$MODEL")
SID=$(basename "$BK" | cut -c1-10)
{ echo "snapshot=$SID|Computer|$NB|$NN|verified|$NA"
  echo "snapshot=$SID|SD card|$NB|$NN|verified|$NA"                                       # demo
  echo "snapshot=2026-12-10|Internal storage|$NB|$NN|verified|0"                          # demo
} >> "$MODEL"
# Storage. The preview browses a demo folder tree (names only, empty sparse files); the phone model uses the
# device profile's mount points, and rb-ui reads those live.
D=$OUTDIR/demo; rm -rf "$D"; mkdir -p "$D"/sd/{DCIM,Download,Pictures,RobustBoot-backup/$SID,TWRP}
mk(){ : > "$1"; truncate -s "$2" "$1"; }
mk "$D/sd/Download/lineage-22.2-20261201-nightly-${DEVICE_CODENAME}-signed.zip" 1180M
mk "$D/sd/Download/MindTheGapps-15.0.0-arm64.zip" 160M
mk "$D/sd/Download/boot-hybris.img" 22M
mk "$D/sd/Download/twrp-3.7.1-${DEVICE_CODENAME}.img" 31M
mk "$D/sd/Download/notes.txt" 2K
grep -v '^storage=' "$MODEL" > "$OUTDIR/model-phone.txt"
{ echo "storage=Internal storage|/out/demo/internal|internal"      # demo: not there = locked, as on the phone
  echo "storage=SD card|/out/demo/sd|sd|vfat"                      # demo
  echo "storage=USB drive|/out/demo/usb|usb"; } >> "$MODEL"
{ [ -n "${STORAGE_INTERNAL:-}" ] && echo "storage=Internal storage|$STORAGE_INTERNAL|internal"
  [ -n "${STORAGE_SD:-}" ] && echo "storage=SD card|$STORAGE_SD|sd"
  [ -n "${STORAGE_USB:-}" ] && echo "storage=USB drive|$STORAGE_USB|usb"; true; } >> "$OUTDIR/model-phone.txt"
docker run --rm -v rb-tools-work:/work -v "$RB_ROOT:/rb:ro" -v "$OUTDIR:/out" -e MODEL=/out/model.txt -e SNAPSHOT=/out \
  -e RB_TOOLS_MARCH="$RB_TOOLS_MARCH" robustboot-rbtools:1 bash /rb/core/rb-ui/build.sh
