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
  echo "demo_done=6"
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
docker run --rm -v rb-tools-work:/work -v "$RB_ROOT:/rb:ro" -v "$OUTDIR:/out" -e MODEL=/out/model.txt -e SNAPSHOT=/out \
  -e RB_TOOLS_MARCH="$RB_TOOLS_MARCH" robustboot-rbtools:1 bash /rb/core/rb-ui/build.sh
