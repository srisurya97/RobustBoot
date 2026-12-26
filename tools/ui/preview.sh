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
KVER=$(sed -n 's/^Linux version \([^ ]*\).*/\1/p' "$RB_ROOT/../build/kernel-dist/${RB_FAMILY:-$RB_DEVICE_ID}/robustboot/version.txt" 2>/dev/null || true)
OS=$(sed -n 's/^\[ro.lineage.build.version\]: \[\(.*\)\]/LineageOS \1/p' "$BK/meta/getprop.txt" 2>/dev/null | head -1)
{
  echo "# rb-ui model for $RB_DEVICE_ID (preview: values marked demo are invented)"
  echo "device_name=$DEVICE_NAME"; echo "codename=$DEVICE_CODENAME"; echo "kernel=${KVER:-$KERNEL_VERSION}"
  echo "guard=on"
  echo "last_backup=Backup $(basename "$BK" | cut -c1-10) verified"
  echo "os_name=${OS:-Android}"; echo "recovery_name=TWRP (recovery partition)"
  echo "today=$(date +%F)"
  echo "dest_info=SD card: 21.4 GiB free (demo). Internal storage is /data/media: usable once /data is unlocked."
  echo "battery=78"; echo "cpu_temp=41"; echo "time=14:32"                                                  # demo
  # adb as the phone would report it (live on the phone; demo here): USB on, wireless on, two computers
  echo "adb_usb=connected"; echo "adb_tcp_port=5555"; echo "adb_secure=0"; echo "adb_port=5555"
  echo "wifi_ip=192.168.1.11"; echo "adb_peer=192.168.1.20:50412"; echo "adb_peer=192.168.1.34:41877"   # demo
  echo "adb_blocked=192.168.1.52"                                                       # demo
  echo "usb_ip=10.15.19.1"; echo "pstore=Last boot's log saved"
  # Wi-Fi (demo): connected, four networks found, one saved
  echo "wifi_state=connected Home-5G|192.168.1.11"; echo "wifi_saved_demo=Home-5G"
  echo "wifi_net=-46|1|Home-5G"; echo "wifi_net=-61|1|Home"; echo "wifi_net=-74|0|Cafe Guest"; echo "wifi_net=-83|1|Neighbour"
  echo "data_locked=${DATA_LOCKED:-}"   # e.g. "0 screen lock pattern": the unlock screen for that lock
  [ -z "${ANDROID_LOCK:-}" ] || echo "demo_android_lock=$ANDROID_LOCK"
  echo "demo_done=6"; echo "byname=$BYNAME"; echo "super_name=$SUPER_METADATA_PART"; echo "timezone=$(date +%Z)"
  echo "boot_kernel=$(sed -n 's/^\[ro.kernel.version\]: \[\(.*\)\]/\1/p' "$BK/meta/getprop.txt" 2>/dev/null | head -1)"
  # Boot menu. The LineageOS entry's kernel version is read from the backed-up boot.img; where the entries are
  # stored, and the Sailfish entry, are demo.
  LKV=$(python3 -c 'import sys,struct,zlib
b=open(sys.argv[1],"rb").read(); ks=struct.unpack("<I",b[8:12])[0]; ps=struct.unpack("<I",b[36:40])[0]
k=zlib.decompressobj(31).decompress(b[ps:ps+ks]); i=k.find(b"Linux version ")
print(k[i+14:k.index(b" ",i+14)].decode())' "$BK/boot.img" 2>/dev/null || echo "?")
  echo "bootentry=lineage|${OS:-Android}|android|$LKV|SD card: RobustBoot/boot/lineage|default"      # demo location
  # What that system uses, from the backup's mounts and super layout (rbd reads the system's fstab instead):
  # sys = its own system (super pieces), data = /data, cache, meta = /metadata, fw = hardware firmware mounts
  python3 - "$BK/meta" <<'PY'
import sys,re,os
m=sys.argv[1]; gpt={}
for l in open(m+'/gpt-table.txt'):
    f=l.split()
    if len(f)>=2: gpt[f[0]]=f[1]
roles=[]
supers=re.findall(r'Partition name: (\S+)', open(m+'/lpdump.txt').read())
roles+=[(n,'sys') for n in supers]
for l in open(m+'/mounts.txt'):
    f=l.split()
    if len(f)<3: continue
    dev,mp=os.path.basename(f[0]),f[2]
    if mp=='/data': roles.append(('userdata','data'))     # Android mounts userdata at /data (through dm)
    elif dev in gpt:
        r='cache' if mp=='/cache' else 'meta' if mp=='/metadata' else 'fw' if mp.startswith(('/vendor','/mnt/vendor','/firmware','/persist')) else None
        if r: roles.append((gpt[dev],r))
seen=[]; [seen.append(x) for x in roles if x not in seen]
print('bootuses=lineage|'+','.join(f'{n}:{r}' for n,r in seen))
# The /data filesystem: type from the mounts, metadata encryption from getprop, used space from df.txt if recorded
meta='metadata' if '[ro.crypto.metadata.enabled]: [true]' in open(m+'/getprop.txt').read() else 'none'
used=0
if os.path.exists(m+'/df.txt'):
    for l in open(m+'/df.txt'):
        f=l.split()
        if len(f)>=6 and f[5].startswith('/data') or (len(f)>=6 and f[0].startswith('/dev/block/dm')):
            used=int(f[2])*1024; break
for l in open(m+'/mounts.txt'):
    f=l.split()
    if len(f)>=5 and f[2]=='/data': print(f'fsinfo=userdata|{f[4]}|{meta}|{used}')
PY
  # Disks and partitions for the boot item editor (on the phone rb-ui reads them live): the eMMC from the backup's
  # GPT table, each filesystem from the backed-up image's superblock; the SD card as a demo (one vfat partition)
  python3 - "$BK" <<'PY'
import sys,os,struct
bk=sys.argv[1]; m=bk+'/meta'
sec=int(open(m+'/disk_sectors.txt').read().split()[0])
import re
first=open(m+'/gpt-table.txt').readline().split()[0]
print(f"disk={re.sub(r'p[0-9]+$','',first)}|Internal eMMC|{sec*512}")   # the disk the GPT table belongs to
def fs(name):
    p=f'{bk}/{name}.img'
    try: b=open(p,'rb').read(8192)
    except OSError: return 'unknown'
    if len(b)<8192: return '?'
    if b[:8]==b'ANDROID!': return 'boot image'
    if b[1080:1082]==bytes([0x53,0xEF]): return 'ext4'
    v=struct.unpack('<I',b[1024:1028])[0]
    if v==0xF2F52010: return 'f2fs'
    if v==0xE0F5E1E2: return 'erofs'
    if struct.unpack('<I',b[4096:4100])[0]==0x616c4467: return 'super'
    if b[0x52:0x57]==b'FAT32' or b[0x36:0x39]==b'FAT': return 'vfat'
    if not any(b): return 'empty'
    return 'unknown'
for l in open(m+'/gpt-table.txt'):
    f=l.split()
    if len(f)<4: continue
    st=int(f[2].split('=')[1]); n=int(f[3].split('=')[1])
    print(f'dpart={f[0]}|{f[1]}|{st*512}|{n*512}|{fs(f[1])}')
print('disk=mmcblk1|SD card|7948206080'); print('dpart=mmcblk1p1||1048576|7947157504|vfat')   # demo
PY
  echo "bootmenu_show=always"; echo "bootmenu_wait=30"; echo "bootmenu_remember=1"; echo "booted_from=boot partition"
  echo "boot_holds=robustboot|0.1.0 2612140930|differs|0.1.0 2612151030"   # demo: recovery was updated
  [ -z "${ADDON_ZIP:-}" ] || echo "demo_addon_zip=1"   # Install, with an add-on chosen
  echo "demo_addons=RobustBrowserLite:pages and downloads"; echo "lock=0"; echo "lock_timeout=60"; echo "lock_pin_demo=1234"   # demo PIN; rbd keeps a salted hash
  # the backed-up boot image's real size (header + page-aligned kernel and ramdisk), for the "not installed yet" model
  OSIMG=$(python3 -c 'import sys,struct
b=open(sys.argv[1],"rb").read(48); ks,rs=struct.unpack("<I",b[8:12])[0],struct.unpack("<I",b[16:20])[0]
ps=struct.unpack("<I",b[36:40])[0]; r=lambda x:(x+ps-1)//ps*ps
print(ps+r(ks)+r(rs))' "$BK/boot.img" 2>/dev/null || echo 0)
  # the partition sheet's example (cache): device from the backup's GPT table, filesystem from its image's superblock
  CDEV=$(awk '$2=="cache"{print $1}' "$BK/meta/gpt-table.txt")
  CFS=$(python3 -c 'import sys
b=open(sys.argv[1],"rb").read(2048)
print("ext4" if b[1080:1082]==bytes([0x53,0xEF]) else "f2fs" if b[1024:1028]==bytes([0x10,0x20,0xF5,0xF2]) else "")' "$BK/cache.img" 2>/dev/null || true)
  [ -n "$CDEV" ] && echo "fs_cache=/dev/block/$CDEV|$CFS|"
  echo "demo_klog=(on the phone: the newest kernel messages, read live)"
  echo "demo_oplog=[10:41:02] == Backup to the SD card\\n[10:41:02] -> boot\\n[10:41:02] + dd if=/dev/block/by-name/boot of=.../boot.img \\n[10:41:03]    ok boot  64.0 MiB\\n[10:41:03] -> system\\n[10:41:05]    412 of 3072 MiB  (13%)\\n[10:41:07]    798 of 3072 MiB  (25%)"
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
# Magisk lives in boot: magiskinit in the boot image's ramdisk. Checked in the backed-up boot.img (gzip or lzma ramdisk).
MAGISK=$(python3 - "$BK/boot.img" <<'PY'
import sys, struct, gzip, lzma
try:
    b = open(sys.argv[1], "rb").read()
    ks, _, rs = struct.unpack("<3I", b[8:20]); ps = struct.unpack("<I", b[36:40])[0]
    rd = b[ps * ((ks + ps - 1) // ps + 1):][:rs]
    try: d = gzip.decompress(rd)
    except Exception: d = lzma.decompress(rd)
    print("installed|magiskinit found in boot" if b"magiskinit" in d else "none|No magiskinit in boot")
except Exception:
    print("unknown|Boot could not be read")
PY
)
MAGISK="$MAGISK (checked in the $SID backup)"
# Demo Magisk modules, in Magisk's own layout: <id>/module.prop and its disable/remove/update flag files
mod(){ mkdir -p "$1/$2"; printf 'id=%s\nname=%s\nversion=%s\nversionCode=1\nauthor=%s\ndescription=%s\n' "$2" "$3" "$4" "$5" "$6" > "$1/$2/module.prop"; }
mkmods(){ rm -rf "$1"; mod "$1" hosts "Systemless Hosts" v1.0 Magisk "Makes /system/etc/hosts writable without touching system"
  mod "$1" volume-steps "More volume steps" v2.1 demo "30 volume steps instead of 15"; touch "$1/volume-steps/disable"
  mod "$1" font-inter "Font: Inter" v4.0 demo "Replaces the system font"; touch "$1/font-inter/update"
  mod "$1" old-tweak "Old tweak" v0.3 demo "Was causing a bootloop"; touch "$1/old-tweak/remove"; }
mkmods "$D/magisk"
mkmods "$OUTDIR/phone-magisk-demo"
grep -v '^storage=' "$MODEL" > "$OUTDIR/model-phone.txt"
{ echo "magisk=installed|Magisk 27.0 in boot (demo)"; echo "magisk_modules=/out/demo/magisk"; echo "magisk_demo=1"; } >> "$MODEL"
echo "magisk=$MAGISK" >> "$OUTDIR/model-phone.txt"
{ echo "storage=Internal storage|/out/demo/internal|internal"      # demo: not there = locked, as on the phone
  echo "storage=SD card|/out/demo/sd|sd|vfat"                      # demo
  echo "storage=USB drive|/out/demo/usb|usb"; } >> "$MODEL"
{ [ -n "${STORAGE_INTERNAL:-}" ] && echo "storage=Internal storage|$STORAGE_INTERNAL|internal"
  [ -n "${STORAGE_SD:-}" ] && echo "storage=SD card|$STORAGE_SD|sd"
  [ -n "${STORAGE_USB:-}" ] && echo "storage=USB drive|$STORAGE_USB|usb"; true; } >> "$OUTDIR/model-phone.txt"
# the same phone model with demo modules (pushed to /tmp/rb-demo-magisk), to show the module list on a phone without Magisk
{ grep -v '^magisk=' "$OUTDIR/model-phone.txt"; echo "magisk=installed|Magisk 27.0 in boot (demo: this phone has none)"
  echo "magisk_modules=/tmp/rb-demo-magisk"; echo "magisk_demo=1"; } > "$OUTDIR/model-phone-magisk-demo.txt"
# RobustBoot started from recovery, boot still holds the system's own image (before installing to boot): no entries
{ grep -v '^bootentry=\|^booted_from=\|^boot_holds=' "$OUTDIR/model-phone.txt"; echo "booted_from=recovery"
  echo "boot_holds=os|${OS:-Android}|$LKV|$OSIMG"
  # the system in boot starts from the boot partition (the boot menu's kexec reads it there)
  echo "bootimg=lineage|$BYNAME/boot"; } > "$OUTDIR/model-phone-fresh.txt"
# RobustBoot started from recovery while it is installed in boot (uninstall)
{ grep -v '^booted_from=' "$OUTDIR/model-phone.txt"; echo "booted_from=recovery"; } \
  > "$OUTDIR/model-phone-recovery.txt"
docker run --rm -v rb-tools-work:/work -v "$RB_ROOT:/rb:ro" -v "$OUTDIR:/out" -e MODEL=/out/model.txt -e RB_UI_CONTROLS -e RB_UI_ARGS -e SNAPSHOT=/out \
  -e RB_TOOLS_MARCH="$RB_TOOLS_MARCH" -e RB_VERSION="$(cat "$RB_ROOT/VERSION")" \
  -e RB_BUILD="$(git -C "$RB_ROOT" rev-parse --short HEAD)$(git -C "$RB_ROOT" diff --quiet HEAD || echo +), $(date +%F)" \
  robustboot-rbtools:1 bash /rb/core/rb-ui/build.sh
