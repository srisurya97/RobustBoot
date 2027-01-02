#!/system/bin/sh
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# rb-report.sh: everything that helps to find a fault, in one go: this phone, RobustBoot, every installed system, the last starts.
#   rb-report.sh [folder]    default /tmp/rb-report: status (what it is doing, a line each), facts.txt (key=value, for programs), and
#                            the texts. A plugin with the right "report" sees that folder, read-only (docs/design/ADDONS.md); the
#                            same as a zip goes to the SD card, the internal storage or a USB drive
# It reads partitions and changes none: whatever is opened, is opened through a device that cannot write, in a mount space of its own.
# Every part of it runs on its own with a time limit: one that hangs or dies costs only itself ("skip <part>|<why>" in status), the
# rest is collected and the zip is made all the same. What a tool complained about is in robustboot/report-errors.txt.
# Private data is left out or removed: Wi-Fi names and passwords, addresses, serial numbers, accounts, files, messages.
BB=/rb/bin/busybox; BY=$(sed -n 's/^BYNAME=//p' /rb/device.env | tr -d '"'); BY=${BY:-/dev/block/by-name}; KEEP=4000000
export PATH=/rb/bin:/system/bin
[ "$1" = inside ] || exec $BB unshare -m $BB sh "$0" inside "${1:-/tmp/rb-report}"
mount --make-rprivate / 2>/dev/null
R=$2; case $R in /tmp/?*) ;; *) echo "only below /tmp"; exit 2 ;; esac
umask 022; mkdir -p "$R"; rm -rf "${R:?}"/*; : > "$R/status"; : > "$R/facts.txt"
for o in /tmp/.rb-report.*; do [ -d "$o" ] && ! kill -0 "$(cat $o/pid 2>/dev/null)" 2>/dev/null && rm -rf "$o"; done   # left by one that was killed
W=$(mktemp -d /tmp/.rb-report.XXXXXX) || { echo "fail no free memory to work in" >> "$R/status"; exit 1; }
exec 2>> $W/errors
echo $$ > $W/pid
D=$W/dbg; mkdir -p "$D"; T=/proc/device-tree; S=0; M=$W/root0; mkdir -p $M; HUNG=""
say() { echo "$*" >> "$R/status"; }
step() { say "step $*"; }
close_it() { umount $M/proc; umount $M || umount -l $M; [ ! -s $W/lo$S ] || losetup -d $(cat $W/lo$S); rm -f $W/lo$S; } 2>/dev/null
kill_tree() { for c_ in $(cat /proc/$1/task/*/children 2>/dev/null || pgrep -P $1); do kill_tree $c_ $2; done; kill -${2:-TERM} $1 2>/dev/null; }
# how long, a name for people, what to run: on its own, with an end in any case
part() {
    S=$((S + 1)); M=$W/root$S; mkdir -p $M; rm -f $W/ended; echo "its start" > $W/at; n_=$1; nm_=$2; shift 2
    step "$nm_"; echo "== $nm_" >> $W/errors
    ( trap - EXIT INT TERM HUP; "$@"; : > $W/ended ) & p_=$!
    i_=0; while [ ! -e $W/ended ] && [ $i_ -lt $((n_ * 5)) ] && case $(cut -d' ' -f3 /proc/$p_/stat 2>/dev/null) in ""|Z) false ;; esac; do sleep 0.2; i_=$((i_ + 1)); done
    if [ -e $W/ended ]; then wait $p_
    else
        [ $i_ -lt $((n_ * 5)) ] && why_="it ended early" || why_="no end after $n_ s"
        kill_tree $p_; sleep 0.3; kill_tree $p_ KILL
        say "skip $nm_|$why_, after $(cat $W/at)"; echo "$nm_ ($why_, after $(cat $W/at))" >> $W/skipped
        echo "-- $why_, after $(cat $W/at)" >> $W/errors; [ ! -d /proc/$p_ ] || HUNG=1
    fi
    close_it
}
tidy() { [ -z "$p_" ] || [ -e $W/ended ] || { kill_tree $p_; sleep 0.2; kill_tree $p_ KILL; }; close_it; umount $D; grep -q " $W/" /proc/mounts || rm -rf "${W:?}"; } 2>/dev/null
trap tidy EXIT; trap 'say "stopped"; exit 1' INT TERM HUP
opt() { sed -n "s/^$1=//p" /rb/device.env | head -1 | tr -d '"'; }

# private data out. $W/own: this phone's own numbers, taken from where the kernel keeps them, only to remove them
{ sed 's/.*androidboot.serialno=\([^ ]*\).*/\1/;t;d' /proc/cmdline; tr -d '\0' < /proc/device-tree/serial-number; echo
  cat /sys/devices/soc0/serial_number /sys/block/mmcblk*/device/serial /sys/block/mmcblk*/device/cid; getprop ro.serialno; getprop ro.boot.serialno; } 2>/dev/null |
    grep -E '^[A-Za-z0-9]{6,}$' | sort -u | sed 's/.*/s,&,(removed),g/' > $W/own
cat >> $W/own <<'E'
s/(^|[^0-9A-Za-z])([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}($|[^0-9A-Za-z])/\1(address removed)\3/g
s/(^|[^0-9A-Za-z-])([0-9A-Fa-f]{2}-){5}[0-9A-Fa-f]{2}($|[^0-9A-Za-z-])/\1(address removed)\3/g
s/(serial_?(no|number)|cpuid|cpu_id|imei|meid|[a-z_]*mac(addr|address)?)(["']?[=:] *)[^ ,;]+/\1\4(removed)/Ig
s/(ssid|psk|password|passphrase)(["']?[=:] *)("[^"]*"|'[^']*'|[^ ,;]+)/\1\2(removed)/Ig
s/(^|[^0-9A-Za-z.])([0-9]{11,17}|\+[0-9]{8,17})($|[^0-9A-Za-z.])/\1(number removed)\3/g
s/(^|[^0-9.])([1-9][0-9]{0,2}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3})($|[^0-9.])/\1(address removed)\3/g
s/(^|[^0-9a-z])(fe80|fd[0-9a-f]{2}|2[0-9a-f]{3}):[0-9a-f:]{4,}/\1(address removed)/Ig
s,(https?|ftp|content|geo|tel|sms|mailto):[^ ]+,\1:(removed),Ig
s/[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.(com|net|org|edu|io|me|info|co|de|fr|ru|in|br|uk|eu|it|es|pl|id)($|[^A-Za-z])/(mail removed)\2/g
s,(/sdcard1|/sdcard|/usb_otg|/data/media/[0-9]+|/media/[0-9]+|/storage/[^/ ]+|/mnt/rbo?s?/[^/]+)/([^"'|]*/)?([^/"'|]*\.(zip|img))($|["' |]),\1/(folder removed)/\3\5,g
s,(/sdcard1|/sdcard|/usb_otg|/data/media/[0-9]+|/media/[0-9]+|/storage/[^/ ]+)/[^"'|]*,\1/(name removed),g
s,/home/phone/(Documents|Downloads|Music|Pictures|Videos)/[^"'|]*,/home/phone/\1/(name removed),g
E
names() { sed -n 's/^[ "]*ssid=\(.*\)/\1/p; s/^ *"\([^"]*\)": *$/\1/p' | tr -d '"' | grep -E '^.{4,32}$' | sort -u | sed 's/[^A-Za-z0-9 _-]/./g; s/.*/s,(^|[^A-Za-z0-9])&($|[^A-Za-z0-9]),\1(Wi-Fi name removed)\2,g/' >> $W/own; }
[ ! -f /cache/robustboot/wifi/wpa.conf ] || names < /cache/robustboot/wifi/wpa.conf
DROP='ssid|wpa_supplicant|wpa_cli|NetworkManager|audit|ofono|telephony|imsi|iccid|geoclue|latitude|longitude|account|lock_hash|lock_salt|notification|contacts|messag(e|ing)-app|lomiri-app-launch|app-lomiri'
clean() { tr -cd '\11\12\40-\176' | grep -viE "$DROP" | sed -E -f $W/own | head -c $KEEP; }
room() { [ "$(awk '/^MemAvailable/ {print int($2 / 1024)}' /proc/meminfo)" -gt 120 ]; }   # everything collected lies in memory: what other programs need is left
put() {   # an empty text is not kept (false)
    echo "$1" > $W/at; room || { echo "$1" >> $W/nothing; echo "$1: left out, too little free memory" >&2; return 1; }
    clean > $W/one$S; [ -s $W/one$S ] || { echo "$1" >> $W/nothing; return 1; }
    mkdir -p "$R/$(dirname "$1")" && cat $W/one$S > "$R/$1"
}
fact() { k_=$1; shift; [ -z "$*" ] || echo "$k_" > $W/at; printf '%s=%s\n' "$k_" "$(echo "$*" | tr '\n' ' ' | clean | sed 's/ *$//' | cut -c1-300)" >> "$R/facts.txt"; }
see() { for f_ in "$@"; do [ -f "$f_" ] && [ -r "$f_" ] || continue; printf '%s: ' "$f_"; timeout 5 head -c 4000 "$f_" 2>/dev/null | tr '\n\0' '  '; echo; done; }
one() { timeout 5 head -c 400 "$1" 2>/dev/null | tr '\n\0' '  ' | sed 's/ *$//'; }
cat /proc/mounts > $W/mounts
open_ro() {   # device, file systems to try [offset in bytes]: open at $M, through a loop device that cannot write
    d_=$1; shift; o_=0; case $1 in [0-9]*) o_=$1; shift ;; esac
    lo_=$(losetup -f) && losetup -r -o $o_ $lo_ "$d_" || return 1
    echo $lo_ > $W/lo$S
    if [ "$(blockdev --getro $lo_)" = 1 ]; then
        for t in "$@"; do
            case $t in ext4) o=ro,noload ;; f2fs) o=ro,norecovery ;; *) o=ro ;; esac
            timeout -k 2 20 mount -t $t -o $o $lo_ $M && return 0
        done
    fi
    close_it; return 1
}
# RobustBoot's own storage: when it did not open by itself, its kept logs are read from the closed partition
CF=/cache/robustboot
img_look() {   # a boot image: its sizes, checksum over the whole of it, name, command line and its kernel's version
    i_=$1; set -- $(head -c 48 "$i_" 2>/dev/null | od -An -v -tu4 | tr '\n' ' ')
    [ "$1 $2" = "1380208193 558123343" ] || { echo "not a boot image"; return; }   # ANDROID!
    pg=${10}; case $pg in 2048|4096|8192|16384) ;; *) echo "page size $pg"; return ;; esac
    n=$((1 + ($3 + pg - 1) / pg + ($5 + pg - 1) / pg + ($7 + pg - 1) / pg)); [ "${11}" -gt 4 ] && [ "${11}" -lt 100000000 ] && n=$((n + (${11} + pg - 1) / pg))
    echo "kernel $3 bytes, ramdisk $5 bytes, page $pg, whole image $((n * pg)) bytes"
    echo "sha256 $(dd if="$i_" bs=$pg count=$n 2>/dev/null | sha256sum | cut -d' ' -f1)"
    echo "name $(dd if="$i_" bs=1 skip=48 count=16 2>/dev/null | tr -d '\0')"
    echo "command line $(dd if="$i_" bs=1 skip=64 count=512 2>/dev/null | tr -d '\0')"
    dd if="$i_" bs=$pg skip=1 2>/dev/null | head -c "$3" | gunzip 2>/dev/null | grep -aom1 'Linux version [ -~]*'
}

full() {   # partition: what is in it, without taking anything of it: empty, or the file system's name, or data
    d_=$(readlink -f "$BY/$1"); [ -b "$d_" ] || { echo missing; return; }
    t_=$(timeout 10 blkid -o value -s TYPE "$d_" 2>/dev/null | head -1); [ -z "$t_" ] || { echo "$t_"; return; }
    if [ "$(timeout 20 head -c 4194304 "$d_" 2>/dev/null | tr -d '\000\377' | head -c 1 | wc -c)" = 0 ]; then echo empty; else echo data; fi
}
busy() { l=$(readlink /tmp/rb-op.lock); l=${l##*/}; case $l in ""|*[!0-9]*) false ;; *) kill -0 "$l" 2>/dev/null ;; esac; }   # a job writes to partitions: systems are left alone
rbv=$(sed -n 's/^ro.robustboot.version=//p' /rb/prop.default); p_rb() {
fact rb_version "${rbv:-?}"; fact rb_build "$(one /rb/label.txt)"; fact kernel "$(uname -r)"
fact model "$(opt DEVICE_NAME)"; fact codename "$(opt DEVICE_CODENAME)"; fact dt_model "$(one $T/model)"
fact mode "$(sed 's/.*rb.slot=boot.*/boot/;t;s/.*/recovery/' /proc/cmdline)"; fact up "$(cut -d. -f1 /proc/uptime)"; fact clock "$(date '+%Y-%m-%d %H:%M')"
{ echo "RobustBoot ${rbv:-?}"; cat /proc/version; cat /rb/label.txt; date; uptime; free; df -k; } 2>/dev/null | put robustboot/version.txt
put robustboot/kernel-log.txt < $W/dmesg
sed -e 's/^\(state: [a-z]*\) .*|.*/\1/; s/^\(state: \(connecting\|nojoin\)\) .*/\1/; /^udhcpc:/d' /tmp/rb-wifi.log 2>/dev/null | put robustboot/rb-wifi.log.txt
for f in /tmp/rb-start.log /tmp/rb-init.log /tmp/rb-ui.log /tmp/rb-op.log /tmp/rb-op.status /tmp/rb-boot.status /tmp/rb-model.err /tmp/recovery.log /tmp/rb-boot.log /tmp/rb-adbd.log /tmp/rb-clock.log /tmp/rb-props.boot /tmp/rb-addon-*.log; do [ -f "$f" ] && put "robustboot/${f##*/}.txt" < "$f"; done
grep -E '^(boot|menu|brightness|orientation|ground|accent|time_zone|install)[a-z_]*=' $CF/settings.conf 2>/dev/null | put robustboot/settings.txt
fact job_running "$(busy && echo 1 || echo 0)"; fact last_job "$(sed -n 's/^title //p' /tmp/rb-op.status 2>/dev/null | tail -1)"; fact last_job_failed "$(sed -n 's/^fail //p' /tmp/rb-op.status 2>/dev/null | tail -1)"
fact failed_jobs "$(grep -c '\] FAIL ' /tmp/rb-op.log 2>/dev/null)"
grep -q ' /cache ' $W/mounts && fact cache_open 1 || fact cache_open 0
fact disk_errors "$(grep -ciE 'mmc[0-9].*(error|timeout)|I/O error|critical (medium|target) error' $W/dmesg)"
fact fs_errors "$(grep -iE '(EXT4-fs|F2FS-fs|FAT-fs|erofs).*(error|corrupt)' $W/dmesg | grep -vc 'not properly unmounted')"
fact kernel_faults "$(grep -cE 'Unable to handle kernel|Internal error: |kernel BUG at|WARNING: |Oops' $W/dmesg)"
}

p_jobs() {   # what RobustBoot did, also before the last restart (rb-do.sh keeps the logs of installs, partition changes and failures)
    n=0; for f in $CF/job-logs/*.gz; do [ -f "$f" ] || continue; gunzip -c "$f" > $W/jl; b=$(basename "$f" .txt.gz); put "jobs/$b.txt" < $W/jl
        # job=<number>|<ok or fail>|<what>|<why it failed>
        fact job "${b%%-*}|${b##*-}|$(sed -n 's/^title //p' $W/jl | tail -1)|$(sed -n 's/^fail //p' $W/jl | tail -1)"; n=$((n + 1)); done
    fact kept_jobs $n
    for x in last-launch made; do [ -f $CF/$x ] && { echo "== $x"; cat $CF/$x; }; done | put robustboot/notes.txt
    grep -E '^(boot|disk|dpart|part|guard|fs_cache|super|os_parts|booted|storage|recovery_name|byname)[a-z_]*=' /tmp/rb-model.txt | put robustboot/model.txt
    fact boot_holds "$(sed -n 's/^boot_holds=//p' /tmp/rb-model.txt | head -1)"
    $BB ps -o pid,ppid,stat,rss,time,comm | put robustboot/programs.txt
    fact stuck_programs "$($BB ps -o stat,comm | awk '$1 ~ /^D/ && $2 !~ /^\[?(kworker|mmcqd|jbd2|f2fs|ps)/ {print $2}' | sort | uniq -c | head -5)"
    fact screen_program "$(pgrep -x rb-ui | wc -l)"
}
p_cache() {   # RobustBoot's own storage did not open: its kept logs and entries, copied from the closed partition
    fact cache_type "$(timeout 10 blkid -o value -s TYPE $BY/cache)"
    open_ro "$(readlink -f $BY/cache)" ext4 f2fs || { fact cache_readable 0; return; }
    fact cache_readable 1; mkdir -p $W/cf.new; for x in kernel-logs job-logs items settings.conf last-launch made; do [ -e $M/robustboot/$x ] && cp -r $M/robustboot/$x $W/cf.new/; done
    mv $W/cf.new $W/cf
}

p_cpu() {
fact cpus "$(ls -d /sys/devices/system/cpu/cpu[0-9]* | wc -l)"; fact cpus_on "$(one /sys/devices/system/cpu/online)"
fact cpu_groups "$(ls -d /sys/devices/system/cpu/cpufreq/policy* 2>/dev/null | wc -l)"
{ see /sys/devices/system/cpu/cpufreq/policy*/*; for z in /sys/class/thermal/thermal_zone*; do echo "$(one $z/type) $(one $z/temp)"; done; } | put phone/processor.txt
{ see /sys/class/power_supply/*/type; for x in capacity status health present voltage_now current_now temp charge_full charge_full_design cycle_count input_current_limit online usb_type; do see /sys/class/power_supply/*/$x; done; } | put phone/battery.txt
for p in /sys/class/power_supply/*; do [ "$(one $p/type)" = Battery ] && { fact battery "$(one $p/capacity) $(one $p/status)"; fact battery_temp "$(one $p/temp)"; break; }; done
fact mem_mib "$(awk '/^MemTotal/ {print int($2 / 1024)}' /proc/meminfo)"; fact mem_free_mib "$(awk '/^MemAvailable/ {print int($2 / 1024)}' /proc/meminfo)"
{ see $T/model; for x in machine soc_id revision family raw_version foundry_id hw_platform platform_subtype; do see /sys/devices/soc0/$x; done
  for x in /sys/block/mmcblk[0-9]; do see $x/device/name $x/device/type $x/size $x/device/fwrev $x/device/life_time $x/device/pre_eol_info; done
  cat /proc/meminfo; grep -E 'System RAM|eserved' /proc/iomem; cat /proc/interrupts; } 2>/dev/null | put phone/parts.txt
fact disk_life "$(one "$(dirname "$(readlink -f /sys/class/block/$(basename "$(readlink -f /dev/block/by-name/boot)"))")/device/life_time")"
}

p_screen() {
cat /proc/bus/input/devices | put phone/input-devices.txt
{ for x in /sys/bus/i2c/devices/*; do [ -e $x/name ] && echo "${x##*/} $(one $x/name) driver $(basename "$(readlink $x/driver 2>/dev/null)" 2>/dev/null) node $(readlink $x/of_node 2>/dev/null | sed 's,.*/,,')"; done; } | put phone/i2c-devices.txt
t=$(awk '/^N: /{n = $0} /^B: ABS=/{if (length($0) > 16) print n}' /proc/bus/input/devices | sed 's/N: Name="\(.*\)"/\1/' | head -3 | tr '\n' ';'); fact touch "$t"
grep -iE 'goodix|focaltech|ft[35][0-9x]|edt|himax|synaptics|touch|i2c.*(error|fail|nak)' $W/dmesg | grep -v 'ommand line' | tail -n 400 | put phone/touch-lines.txt
fact touch_found "$(grep -iE 'goodix|focaltech|edt_ft|himax|synaptics' $W/dmesg | grep -iE 'id |version|model|ID ' | grep -v 'ommand line' | tail -2 | sed 's/^\[[^]]*\] *//')"
fact touch_errors "$(grep -iE 'goodix|focaltech|edt_ft|touch' $W/dmesg | grep -ciE 'error|fail|timed out')"
mount -t debugfs none $D 2>/dev/null
tr ' ' '\n' < /proc/cmdline | put display/kernel-command-line.txt
fact panel "$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^mdss_mdp[0-9]*\.panel=//p' | head -1)"
{ cat /proc/fb; for x in name modes mode virtual_size bits_per_pixel state blank msm_fb_type msm_fb_panel_info; do see /sys/class/graphics/fb[0-9]/$x; done; see /sys/class/drm/*/status /sys/class/drm/*/enabled /sys/class/drm/*/dpms /sys/class/drm/*/modes
  for x in type bl_power brightness actual_brightness max_brightness; do see /sys/class/backlight/*/$x /sys/class/leds/*lcd*/$x /sys/class/leds/*wled*/$x; done; } 2>/dev/null | put display/screen-and-backlight.txt
for f in $D/dri/[0-9]*; do [ -f $f/state ] && { echo "== ${f##*/}"; see $f/name; timeout 10 cat $f/state; }; done 2>/dev/null | put display/drm-state.txt
timeout 10 cat $D/regulator/regulator_summary 2>/dev/null | put display/regulators.txt
# only what the kernel has in its memory: a read that asks the chip itself (all pins, all clocks) can restart these phones
for f in $D/clk/*mdss* $D/clk/*dsi* $D/clk/*mdp* $D/clk/*byte* $D/clk/*pclk* $D/clk/*esc*; do [ -d "$f" ] && echo "${f##*/}: rate $(cat "$f/clk_rate"), prepared $(cat "$f/clk_prepare_count"), on $(cat "$f/clk_enable_count")"; done 2>/dev/null | sort -u | put display/clocks.txt
timeout 10 cat $D/devices_deferred 2>/dev/null | put phone/waiting-drivers.txt
grep -iE 'panel|dsi|mdss|mdp|dpu|wled|backlight|lab|ibb|drm|framebuffer' $W/dmesg | grep -v 'ommand line' | put display/kernel-lines.txt
T=/proc/device-tree
if [ -d $T/ ]; then
    { for n in model compatible qcom,board-id qcom,msm-id; do echo $T/$n; done
      find $T/chosen $T/memory* -type f; find $T/ -type d | grep -iE '/[^/]*(panel|dsi|mdss|display|wled|backlight|labibb|lab|ibb|splash|framebuffer|touchscreen)[^/]*$' |
          while read -r n; do find "$n" -maxdepth 1 -type f; done; } 2>/dev/null | sed 's,//*,/,g' | sort -u | tree $T | put display/device-tree.txt
fi
}

p_parts() {
{ echo "name  device  first sector  sectors (512 bytes)  content  class"
  sh /system/bin/rb-part-class.sh > $W/class 2>/dev/null
  for l in $BY/*; do n=${l##*/}; d=$(readlink -f "$l"); d=${d##*/}; [ -e /sys/class/block/$d/size ] || continue; c=$(full $n); echo "$n $c" >> $W/content
    echo "$n  $d  $(cat /sys/class/block/$d/start)  $(cat /sys/class/block/$d/size)  $c  $(awk -v n="$n" '$1 == n {print $2}' $W/class)"; done; } | put phone/partitions.txt
fact empty_parts "$(awk '$2 == "empty" {print $1}' $W/content)"; fact no_name_class "$(awk '$2 == "unknown" {print $1}' $W/class)"
for p in modem dsp persist modemst1 modemst2 fsg; do [ -e $BY/$p ] && fact part_$p "$(full $p)" || fact part_$p missing; done
g=$(sgdisk -v "$(opt DISK)" 2>&1); case $g in *"No problems found"*) fact table ok ;; *) fact table "$(echo "$g" | grep -iE 'problem|corrupt|invalid|overlap|error' | head -3)" ;; esac
awk '{print $1, $2, $3, $4}' $W/mounts | put phone/mounted.txt
for p in SD INTERNAL USB; do f=$(opt STORAGE_$p); fact storage_$(echo $p | tr 'A-Z' 'a-z') "$(df -Pk "$f" 2>/dev/null | awk -v m="$f" 'NR > 1 && $NF != "/" && $NF != "/tmp" {print int($(NF - 2) / 1024), "MiB free of", int($(NF - 4) / 1024)}')"; done
for p in boot recovery; do echo "== partition $p"; [ -e $BY/$p ] && img_look $BY/$p || echo "none"; done | put phone/boot-images.txt
# Android's own message to the recovery: why it gave up on a start ("--reason=...")
[ -e $BY/misc ] && b=$(head -c 2048 $BY/misc | tr '\000' '\n' | tr -cd '\12\40-\176' | grep -E '^(boot-|recovery|--)' | tr '\n' ' ') && fact android_asks "$b"
}

p_disk() {   # the storage itself: its file systems as they describe themselves, the layouts inside partitions, the table
    dk=$(opt DISK)
    { timeout 20 sgdisk -p $dk | grep -viE 'guid|identifier'; echo "-- by the kernel: number, start, size"; for x in /sys/class/block/$(basename $dk)p*; do echo "$(one $x/partition) $(one $x/start) $(one $x/size) $(sed -n 's/^PARTNAME=//p' $x/uevent)"; done | sort -n; } | put phone/partition-table.txt
    # the phone's first bootloader stops at the first empty entry of the table: an entry behind one is not seen by it
    fact table_holes "$(for x in /sys/class/block/$(basename $dk)p*; do one $x/partition; echo; done | sort -n | awk 'NF {if ($1 != l + 1) printf "%d ", l + 1; l = $1}')"
    timeout 20 sgdisk -p $dk | awk '$1 ~ /^[0-9]+$/ {print $1, $2, $3 - $2 + 1}' | sort -n > $W/t1; for x in /sys/class/block/$(basename $dk)p*; do echo "$(one $x/partition) $(one $x/start) $(one $x/size)"; done | sort -n > $W/t2
    cmp -s $W/t1 $W/t2 && fact table_kernel same || fact table_kernel "$(diff $W/t1 $W/t2 | grep -c '^[<>+-][ 0-9]')"
    grep -iE 'mmc|sdhci|blk_update|I/O error|EXT4|F2FS|FAT-fs|exfat|erofs|JBD2' $W/dmesg | tail -n 400 | put phone/storage-lines.txt
    grep -iE 'usb|dwc|ci_hdrc|configfs|gadget|udc|typec|extcon' $W/dmesg | tail -n 300 | put phone/usb-lines.txt
    fact usb "$(one /sys/class/udc/*/state)"; fact usb_resets "$(grep -ciE 'usb.*(disconnect|reset)|gadget.*(suspend|disconnect)' $W/dmesg)"
    bad=""; full_=""
    { while read -r n c; do d=$(readlink -f $BY/$n); echo $n > $W/at
        case $c in
        ext4|ext3|ext2) timeout 10 tune2fs -l $d | grep -E '^(Filesystem (state|features|volume)|Errors|FS Error|First error|Last error|Block (count|size)|Free blocks|Free inodes|Mount count|Last (mount|write|checked))' > $W/fs; echo "== $n $c"; cat $W/fs
            grep -q '^Filesystem state:.*error' $W/fs && bad="$bad $n"
            awk '/^Block count/ {t = $3} /^Free blocks/ {f = $3} END {exit !(t > 100000 && f < t / 50)}' $W/fs && full_="$full_ $n" ;;
        "") ;;
        *) echo "== $n $c"; timeout 10 blkid $d | sed 's/ \(PART\)\{0,1\}UUID="[^"]*"//g; s/ UUID_SUB="[^"]*"//' ;;
        esac
        case $(cat /sys/class/block/${d##*/}/size) in ?????|??????|???????*) timeout 10 rb-lp dump $d > $W/lp 2>/dev/null && [ -s $W/lp ] && { echo "== $n holds dynamic partitions"; cat $W/lp; } ;; esac
      done < $W/content; } > $W/fsall; put phone/file-systems.txt < $W/fsall
    fact fs_marked_bad "$bad"; fact fs_nearly_full "$full_"
    # is there a backup to repair from? partition names only, not the folders'
    for p in SD INTERNAL USB; do f=$(opt STORAGE_$p); [ -d "$f/RobustBoot-backup" ] && find "$f/RobustBoot-backup" -maxdepth 3 -name SHA256SUMS | while read -r x; do awk '{print $2}' "$x"; done; done | sed 's,.*/,,; s,^\*,,; s,\..*,,' | sort -u > $W/bk; fact backup_of "$(cat $W/bk)"
}

p_radio() {
fact wifi "$(sed 's/ .*//' /tmp/rb-wifi.state 2>/dev/null)"; fact wifi_says "$(sed -n 's/^state: \(fail\|error\|failed\) //p' /tmp/rb-wifi.log 2>/dev/null | tail -1)"
{ for x in /sys/class/remoteproc/*; do [ -e "$x/name" ] && echo "$(one $x/name): $(one $x/state), $(one $x/firmware)"; done; ls /sys/class/net; ls /sys/class/ieee80211 2>/dev/null; } | put phone/helper-processors.txt
grep -iE 'wcn|wcnss|pronto|remoteproc|smd|mss|modem|adsp|q6|rmtfs|firmware' $W/dmesg | tail -n 600 | put phone/firmware-lines.txt
fwp=$(opt WIFI_FW_MODEM); fwp=${fwp:-modem}
if [ -e $BY/$fwp ] && open_ro "$(readlink -f $BY/$fwp)" vfat ext4; then
    fact modem_open 1; find $M -type f | sed "s,^$M/,," | tr 'A-Z' 'a-z' > $W/mf
    fact modem_files "$(wc -l < $W/mf)"; fact modem_wifi "$(grep -c '/wcnss\.' $W/mf)"; fact modem_sim "$(grep -cE '/(modem|mba)\.' $W/mf)"
    { cat $M/verinfo/ver_info.txt $M/VERINFO/VER_INFO.TXT 2>/dev/null; sort $W/mf; } | put phone/modem-files.txt; close_it
else fact modem_open 0; fi
# how joining a network went: only the reasons, no names and no addresses
grep -oE 'CTRL-EVENT-[A-Z-]+|reason=[0-9A-Z_]+|status_code=[0-9]+|4-Way Handshake failed|pre-shared key may be incorrect|No network configuration found' /tmp/rb-wpa.log 2>/dev/null | sort | uniq -c > $W/wpa; put robustboot/wifi-reasons.txt < $W/wpa
fact wifi_wrong_key "$(grep -cE '4-Way Handshake failed|WRONG_KEY|may be incorrect' $W/wpa)"
per=$(opt WIFI_FW_PERSIST); per=${per:-persist}
if [ -e $BY/$per ] && open_ro "$(readlink -f $BY/$per)" ext4; then   # names and sizes only: what is in them belongs to this one phone
    fact persist_open 1; fact persist_wifi "$(find $M -name 'WCNSS_qcom_wlan_nv.bin' -size +0 | wc -l)"; (cd $M && find . -type f -exec stat -c '%s %n' {} +) | put phone/persist-names.txt; close_it
else fact persist_open 0; fi
}

tree() { grep -vE 'serial|(kaslr|rng)-seed$|phandle$|/name$|(mac|bd)-address' | rb-show tree "$1"; }   # a device tree as text: folder; its files' names come in
# What this phone is made of: everything that says which part is built in. Chips that answer only a system's own drivers (cameras,
# fingerprint, sensors) are taken from the kept logs of the systems started here. Nothing is asked of a chip by ourselves
p_hw() {
    Q=$D/qcom_socinfo; mount -t debugfs none $D 2>/dev/null
    { echo "== processor"; for x in machine family soc_id revision; do see /sys/devices/soc0/$x; done; grep -viE 'serial|bogomips' /proc/cpuinfo | sort | uniq -c
      echo "== as the first bootloader tells it"; for x in info_fmt build_id pmic_model pmic_die_rev hardware_platform hardware_platform_subtype platform_version accessory_chip foundry_id raw_version; do [ -f $Q/$x ] && echo "$x $(one $Q/$x)"; done
      echo "== firmware"; for x in $Q/*/name; do [ -n "$(one $x)" ] && echo "$(basename "${x%/name}") $(one $x) $(one ${x%name}variant) $(one ${x%name}oem)"; done
      for x in sbl1 rpm tz aboot modem dsp; do [ -b $BY/$x ] && timeout 20 head -c 8000000 $BY/$x | tr '\000' '\n' | grep -aoE '(QC_IMAGE_VERSION_STRING|IMAGE_VARIANT_STRING|OEM_IMAGE_VERSION_STRING)=[ -~]*' | sort -u | head -4 | sed "s/^/$x: /"; done
      echo "== power chips"; for x in /sys/bus/spmi/devices/*; do [ -e $x/of_node ] && echo "${x##*/} $(one $x/of_node/compatible) driver $(basename "$(readlink $x/driver 2>/dev/null)" 2>/dev/null)"; done
    } 2>/dev/null | put hardware/chips.txt
    { for x in /sys/bus/mmc/devices/*; do echo "== ${x##*/}"; for k in type name manfid oemid date fwrev hwrev rev scr ssr life_time pre_eol_info raw_rpmb_size_mult cmdq_en preferred_erase_size vendor device; do [ -f $x/$k ] && echo "$k $(one $x/$k)"; done; done
      for x in $D/mmc[0-9]; do [ -f $x/ios ] && { echo "== bus ${x##*/}"; timeout 5 cat $x/ios; }; done; } 2>/dev/null | put hardware/storage-chips.txt
    for b_ in platform i2c spi spmi mmc sdio usb soundwire slimbus; do for x in /sys/bus/$b_/devices/*; do [ -e "$x" ] || continue
        dr=$(readlink $x/driver 2>/dev/null); echo "$b_ ${x##*/} | $(one $x/of_node/compatible) | $(one $x/name)$(one $x/product) | ${dr:+driver }${dr##*/}"; done; done 2>/dev/null | put hardware/devices-and-drivers.txt
    { for x in /sys/class/power_supply/*/uevent; do echo "== $(basename "${x%/uevent}")"; cat $x; done
      for k in thermal leds hwmon rtc remoteproc pwm extcon phy backlight input; do echo "== $k"; for x in /sys/class/$k/*; do [ -e $x ] && echo "${x##*/} $(one $x/type)$(one $x/name) $(readlink -f $x | sed 's,^/sys/devices/,,; s,/[^/]*$,,')"; done; done
      echo "== iio"; for x in /sys/bus/iio/devices/*; do [ -e $x/name ] && echo "${x##*/} $(one $x/name)"; done; } 2>/dev/null | put hardware/power-sensors-lights.txt
    find $T/ -type f 2>/dev/null | sed 's,//*,/,g' | sort | tree $T | put hardware/device-tree.txt
    # the newest log of each other kernel that ran here
    : > $W/seen; : > $W/kn; for f in $(ls -t $CF/kernel-logs/*.gz 2>/dev/null); do
        gunzip -c "$f" 2>/dev/null | tr -cd '\11\12\40-\176' > $W/kl; k=$(sed -n 's/^# kernel: //p' $W/kl | head -1); [ -n "$k" ] && [ "$k" != "$(uname -r)" ] && ! grep -qxF "$k" $W/kn || continue
        [ "$(wc -l < $W/kn)" -lt 5 ] || break
        grep -iE 'match.?id|sensor.*(id|probe|name)|probe.*(succe|sensor)|s5k[0-9]|ov[0-9]{4}|imx[0-9]{3}|hi[0-9]{3,4}|gc[0-9]{4}|eeprom|actuator|flash.*(probe|name)|fpc1|gf[0-9]{3,4}|goodix|focaltech|ft5|himax|synaptics|silead|fingerprint|panel name|PMIC@SID|qpnp|smb[0-9]|bq2[0-9]{3}|aw8|tas2|tfa98|max98|wcn|iris|lis[23]|bm[aig][0-9]|akm|ltr|stk|irled|consumer.?ir' $W/kl |
            grep -E '^(<[0-9]+>)?\[' | grep -viE 'command line|linked as|dropping the link|entity type|probed in built-in|\] (init|apexd[a-z-]*|aconfigd[a-z_:]*|[a-z]*servicemanager)[ :[]' | cut -c1-300 | awk '{l = $0; sub(/^(<[0-9]+>)?\[[^]]*\] */, "", l)} !s[l]++' | head -n 300 > $W/sl
        [ -s $W/sl ] && { echo "$k" >> $W/kn; { echo "== with kernel $k"; cat $W/sl; } >> $W/seen; }
    done; put hardware/seen-by-systems.txt < $W/seen
    sed -n 's/.*match id for \([a-z0-9_]*\) module.*/\1/p' $W/seen | sort -u > $W/cam; sed -n 's/.*match id for \([a-z0-9_]*\) failed.*/\1/p' $W/seen | sort -u > $W/nocam
    fact chip "$(one /sys/devices/soc0/machine) $(one /sys/devices/soc0/revision)"; fact power_chips "$(grep -ohE 'PMI?[0-9]{4} v[0-9.]+' $W/seen | sort -u)"; [ -s $W/seen ] && fact cameras "$(awk 'FILENAME != ARGV[2] {no[$0]; next} !($0 in no)' $W/nocam $W/cam)"
    fact storage_chip "$(for x in /sys/bus/mmc/devices/*; do [ "$(one $x/type)" = MMC ] && echo "$(one $x/name) maker $(one $x/manfid) $(one $x/date)"; done)"
    fact chargers "$(for x in /sys/class/power_supply/*; do echo "${x##*/}"; done)"; fact board "$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^board_id=//p' | head -1)"
}

p_logs() {
n=0
for f in $CF/kernel-logs/*.gz; do [ -f "$f" ] || continue; sh /system/bin/rb-alog.sh kept "$f" $W/ssids > $W/kl || echo "${f##*/}: damaged, what could be read is here" >&2
    [ ! -s $W/ssids ] || { sed 's/^/ssid=/' $W/ssids | names; rm -f $W/ssids; }   # nor in anything collected after this
    put "kept-logs/$(basename "$f" .gz)" < $W/kl && n=$((n + 1))
    # start=<number>|<kernel>|<how it ended>|<marks of faults in it>, the newest last
    e=$(sed -n 's/^# ended: //p' $W/kl | head -1); k=$(sed -n 's/^# kernel: //p' $W/kl | head -1); m=""; b=$(basename "$f")
    grep -q "a53mux: Can't find parent" $W/kl && m="slow clock; "
    p=$(sed '/^===== dmesg/,$d' $W/kl | grep -E 'Kernel panic|Unable to handle kernel|kernel BUG at|Internal error: ' | head -1 | sed 's/^<[0-9]*>//; s/^\[[^]]*\] *//'); [ -z "$p" ] || m="$m$p; "
    p=$(sed '/^===== dmesg/,$d' $W/kl | grep -oE "[a-z_0-9-]*[_-]failed[a-z_0-9:/,-]*|FirstStage[A-Za-z]*: Failed[^\"]*|Failed to mount[^\"]*|No init found|not syncing: VFS[^\"]*|Failed to load firmware[^\"]*" | sort | uniq -c | sort -rn | head -4 | sed 's/^ *[0-9]* //' | tr '\n' ' '); [ -z "$p" ] || m="$m$p"
    fact start "${b%%-*}|$k|$e|$m"
done
for f in /sys/fs/pstore/*; do case $f in */pmsg*) continue ;; esac; [ -f "$f" ] && put kept-logs/pstore-${f##*/}.txt < "$f" && n=$((n + 1)); done
fact kept_logs $n; [ ! -s $CF/no-log ] || fact no_log_start "$(cat $CF/no-log)"
}

fw_sums() {   # folder: checksum and small name of each firmware file in it (sound, Wi-Fi, video, modem, graphics)
    find "$1" -maxdepth 1 -type f 2>/dev/null | while read -r f; do
        b=$(basename "$f" | tr 'A-Z' 'a-z'); case $b in a5[0-9][0-9]*|adsp.*|wcnss.*|venus.*|mba.mbn|modem.*) echo "$(sha256sum < "$f" | cut -d' ' -f1) $b" ;; esac; done | sort -k 2
}
android() {   # item id, its uses=: an Android as it lies on its partitions
    a=systems/$1; sy=$(echo "$2" | tr ',' '\n' | sed -n 's/:sys$//p')
    miss=""; look=""; for l in $sy; do [ -e "$BY/$l" ] || { miss="$miss $l"; continue; }
        # dynamic partitions inside it: opened where they begin (one piece each, as installers make them)
        if timeout 10 rb-lp dump "$(readlink -f "$BY/$l")" > $W/lp 2>/dev/null && [ -s $W/lp ]; then
            put "$a/dynamic-partitions.txt" < $W/lp
            for x in system system_a vendor vendor_a; do o=$(awk -v n=$x '$1 == "extent" && $2 == n {print $3; exit}' $W/lp); [ -z "$o" ] || look="$look $BY/$l:$x:$((o * 512))"; done
        else look="$look $BY/$l::0"; fi; done
    for l in $(echo "$2" | tr ',' '\n' | sed -n 's/:data$//p; s/:meta$//p'); do [ -e "$BY/$l" ] || miss="$miss $l"; done
    [ -z "$miss" ] || fact "system_$1_part_missing" "${miss# }"; opened=0
    for u_ in $(echo "$2" | tr ',' '\n' | sed 's/:.*//'); do [ -e "$BY/$u_" ] || echo "$1: its partition $u_ is not there" >&2; done
    for l in $look; do
        of=${l##*:}; l=${l%:*}; nm=${l##*:}; l=${l%:*}; dv=$(readlink -f "$l"); l=${l##*/}${nm:+-$nm}; echo "$l" > $W/at
        open_ro "$dv" "$of" ext4 erofs f2fs || { echo "$1: $l does not open" >&2; continue; }; opened=$((opened + 1))
        for b in $M/system/build.prop $M/build.prop; do [ -f $b ] && { grep -E '^ro\.(build\.(display|version|type|date|flavor|fingerprint)|system\.build|lineage|product\.(system|cpu)|treble|vndk|crypto|debuggable|adb)' $b | put "$a/${l##*/}-build.txt"
            [ -z "$andr" ] && andr=$(sed -n 's/^ro\.\(system\.\)\{0,1\}build\.version\.release=//p' $b | head -1); }; done
        for f in $M/system/etc $M/etc; do [ -d $f ] && ls $f/init $f/vintf 2>/dev/null | put "$a/${l##*/}-init-files.txt"; done
        for f in $M $M/vendor $M/system/vendor; do [ -d $f/lib/hw ] || continue   # names only: which cameras, sensors and others it brings programs for
            (cd $f && find . -type f 2>/dev/null) | grep -iE 'camera|sensor|finger|fpc|goodix|chromatix|actuator|eeprom|mixer_paths|audio_plat|acdb|nfc|ir\.|lights|vibrat|touch|thermal|\.ko$' | head -n 1500 | put "$a/${l##*/}-hardware-files.txt"; done
        for f in $M/etc/fstab.* $M/system/etc/fstab.*; do [ -f "$f" ] && put "$a/${l##*/}-${f##*/}.txt" < "$f"; done
        for f in $M/firmware $M/etc/firmware $M/vendor/firmware $M/system/vendor/firmware; do [ -d $f ] && fw_sums $f | put "$a/${l##*/}-firmware.txt"; done
        close_it
    done
    [ -z "$look" ] || fact "system_$1_open" $opened
    # its crashes, when its data is open already (otherwise it is encrypted): the heads only, no memory and no names of files
    dd_=$(echo "$2" | tr ',' '\n' | sed -n 's/:data$//p' | head -1); [ -n "$dd_" ] || return 0
    at=$(awk -v d="$(readlink -f "$BY/$dd_")" '$1 == d {print $2; exit}' $W/mounts); [ -n "$at" ] || at=$(awk -v d="/mnt/rbos/$dd_" '$2 == d {print $2; exit}' $W/mounts)
    fact "system_$1_data" "$(full "$dd_")${at:+, open}"; [ -n "$at" ] || return 0
    ls -l $at/tombstones $at/anr $at/system/dropbox 2>/dev/null | put $a/crashes.txt
    for f in $(ls -t $at/tombstones/tombstone_[0-9][0-9] 2>/dev/null | head -6); do sed -n '/^\*\*\*/,/^stack:/p' $f 2>/dev/null | grep -vE '^ *(x[0-9]|lr |sp )' | head -n 80 | put "$a/${f##*/}.txt"; done
    # Android has no journal: its log on the disk (only when switched on in its developer options), and what its system server kept
    # of crashes, hangs and restarts. Apps' own messages are left out. The last lines before a restart are in kept-logs as well
    for f in $(ls -t $at/misc/logd/logcat* 2>/dev/null | head -4); do case $f in *.id) continue ;; *.gz) gunzip -c $f ;; *) cat $f ;; esac; done 2>/dev/null |
        grep -E ' [VDIWEF] (AndroidRuntime|init|ServiceManager|servicemanager|hwservicemanager|Zygote|zygote64|SystemServer|SystemServerTiming|Watchdog|vold|installd|SurfaceFlinger|DEBUG|lowmemorykiller|lmkd|apexd|keystore2|android\.hardware[^ ]*|libprocessgroup|BootReceiver|PowerManagerService|ShutdownThread) *:' | tail -n 15000 | put $a/android-log.txt
    for f in $(ls -t $at/system/dropbox 2>/dev/null | grep -E '^(system_server_|SYSTEM_(BOOT|RESTART|LAST_KMSG|RECOVERY_KMSG|TOMBSTONE|AUDIT|FSCK)|system_app_(crash|anr|native)|data_app_native)' | grep -v '\.lost$' | head -20); do
        echo "== $f"; case $f in *.gz) gunzip -c "$at/system/dropbox/$f" ;; *) cat "$at/system/dropbox/$f" ;; esac 2>/dev/null | head -n 120; done | put $a/android-events.txt
    for f in $at/misc/recovery/last_log $at/misc/recovery/last_kmsg; do [ -f $f ] && put "$a/${f##*/}.txt" < $f; done
    fact "system_$1_crashed" "$(for f in $(ls -t $at/tombstones/tombstone_[0-9][0-9] 2>/dev/null | head -20); do sed -n 's/^.*>>> \(.*\) <<<.*/\1/p' $f | head -1; done | sort | uniq -c | sort -rn | head -5 | sed 's/^ *//' | tr '\n' ';')"
    fact "system_$1_data_free" "$(df -Pk $at | awk 'NR > 1 {print int($(NF - 2) / 1024), "MiB of", int($(NF - 4) / 1024)}')"
    fact "system_$1_crashes" "$(ls $at/tombstones/tombstone_[0-9][0-9] 2>/dev/null | wc -l)"
}
linux() {   # item id, its partition: an Ubuntu Touch or another Linux
    a=systems/$1; r=$(readlink -f "$BY/$2"); [ -b "$r" ] || { fact "system_$1_part_missing" "$2"; return; }
    at=$(awk -v d="$r" '$1 == d {print $2; exit}' $W/mounts); ok=""
    # its file system's journal is not replayed: "ro,noload" alone is not enough, the kernel would still finish deleting files
    if [ -n "$at" ]; then mount --bind "$at" $M 2>/dev/null && mount -o remount,bind,ro $M 2>/dev/null && ok=1; else open_ro "$r" ext4 && ok=1; fi
    [ -n "$ok" ] || { fact "system_$1_open" 0; return; }; fact "system_$1_open" 1
    fact "system_$1_data_free" "$(df -Pk $M | awk 'NR > 1 {print int($(NF - 2) / 1024), "MiB of", int($(NF - 4) / 1024)}')"
    cat $M/etc/NetworkManager/system-connections/* $M/etc/netplan/* 2>/dev/null > $W/uwifi; names < $W/uwifi; rm -f $W/uwifi
    put $a/os-release.txt < $M/etc/os-release
    { fw_sums $M/usr/lib/firmware; fw_sums $M/usr/lib/firmware/qcom; } | put $a/firmware.txt
    awk '/^Package: /{p=$2} /^Version: /{print p, $2}' $M/var/lib/dpkg/status 2>/dev/null | grep -iE '^(lomiri|qtmir|mir|libmir|mesa|libgl|libegl|libgbm|libdrm|lightdm|repowerd|hfd|deviceinfo|systemd |xwayland|libqt5gui)' | put $a/packages.txt
    grep -hE ' (install|upgrade|remove) ' $M/var/log/dpkg.log 2>/dev/null | tail -n 500 | put $a/package-changes.txt
    see $M/var/lib/systemd/backlight/* | sed "s,$M,," | put $a/saved-brightness.txt
    for f in $M/var/log/lightdm/*.log $M/var/lib/systemd/pstore/*; do [ -f "$f" ] && put "$a/$(basename "$f").txt" < "$f"; done
    ls -l $M/var/crash $M/var/lib/systemd/coredump 2>/dev/null | sed "s,$M,," | put $a/crashes.txt
    for f in syslog messages kern.log dmesg boot.log Xorg.0.log; do [ -s $M/var/log/$f ] && tail -n 5000 $M/var/log/$f | grep -iE 'kernel|systemd|init|error|fail|warn|crash|panic|\((EE|WW)\)' | put $a/var-log-$f.txt; done   # a Linux without a journal
    [ -x $M/usr/bin/journalctl ] || { close_it; return; }
    # the system's own reader of its log, only the parts named here: no network, telephone or app messages
    mount -t proc proc $M/proc 2>/dev/null; J="timeout 120 chroot $M /usr/bin/journalctl --no-pager -q -D /var/log/journal"
    $J --list-boots > $W/boots 2>/dev/null
    awk '{for (i = 1; i <= 3; i++) if ($i ~ /^[0-9a-f]+$/ && length($i) == 32) {print $i; break}}' $W/boots > $W/ids; put $a/starts.txt < $W/boots
    fact "system_$1_starts" "$(grep -c . $W/ids)"; n=0
    for id in $(tail -n 3 $W/ids); do
        n=$((n + 1)); $J -b $id -o short-monotonic -t kernel -t systemd -t systemd-logind -t systemd-modules-load -t systemd-backlight -t systemd-pstore -t systemd-shutdown \
            -t lightdm -t sddm -t gdm-session-worker -t greetd -t repowerd -t hfd-service -t screen-keys -t -server -t iio-sensor-proxy -t deviceinfo -t adb-usb -t systemd-coredump 2>/dev/null | put $a/start-$n-log.txt
        $J -b $id -o short-monotonic -t lomiri -t lomiri-system-compositor 2>/dev/null |
            grep -iE 'mir|screen|display|egl|gl |gles|render|drm|gbm|buffer|output|power|orient|terminat|abort|exception|fatal|fail|error|crash' | grep -v 'icon file' | put $a/start-$n-desktop.txt
        # every service's warnings and errors, apps left out
        $J -b $id -o short-monotonic -p warning 2>/dev/null | grep -vE ' (kernel|dbus-daemon|bluetoothd|obexd|ofonod|ModemManager|geoclue|[a-z-]*location[a-z-]*|[a-z0-9-]+(\.[a-z0-9-]+){2,})(\[[0-9]+\])?: ' | head -n 4000 | put $a/start-$n-warnings.txt
    done
    [ -f "$R/$a/start-$n-log.txt" ] && fact "system_$1_failed_services" "$(sed -n 's/.*systemd\[1\]: Failed to start \([^ ]*\).*/\1/p' "$R/$a/start-$n-log.txt" | sort -u | head -8)"
    close_it
}
p_item() {   # one entry of the boot menu
    i=$1; b=${i%/item}; id=${b##*/}; iv() { sed -n "s/^$1=//p" "$i" | head -1; }
    { echo "== $id"; cat "$i"; echo "-- boot.img"; [ -f $b/boot.img ] && img_look $b/boot.img; } | put systems/$id/entry.txt
    fact "system_$id" "$(iv name)"; fact "system_${id}_kernel" "$(iv kernel)"
    # how the maker of this system says the phone is wired, and which drivers its kernel has
    if [ -f $b/boot.img ] && room; then
        d=$R/systems/$id; mkdir -p $d; fact "system_${id}_tree" "$(rb-fdt as-is /sys/firmware/fdt $b/boot.img $d/device-tree.dtb 2>/dev/null)"
        pg=$(head -c 40 $b/boot.img | tail -c 4 | od -An -v -tu4 | tr -d ' '); case $pg in 2048|4096|8192|16384)
            tail -c +$((pg + 1)) $b/boot.img | gunzip -c 2>/dev/null | rb-show config 2>/dev/null | gunzip -c 2>/dev/null | grep -E '^CONFIG_' | put systems/$id/kernel-config.txt ;; esac
    fi
    s=$(iv sha256); if [ ! -s $b/boot.img ]; then fact "system_${id}_image" missing; elif [ -n "$s" ] && [ "$s" != "$(sha256sum < $b/boot.img | cut -d' ' -f1)" ]; then fact "system_${id}_image" changed; else fact "system_${id}_image" ok; fi
    busy && { echo "$id: a job is working on partitions, its system is not opened" >&2; say "note $id was not opened: a job is running"; return; }
    andr=""; k=$(iv kind)
    case $k in android) android "$id" "$(iv uses)"; fact "system_${id}_android" "$andr" ;;
    *) u=$(iv uses | tr ',' '\n' | sed -n 's/:sys$//p' | head -1); [ -z "$u" ] || linux "$id" "$u" ;; esac
}
p_phone() { andr=""; android phone "$(opt OS_PARTS)"; [ -z "$andr" ] || fact system_phone_android "$andr"; }   # an Android in the phone's own partitions that is no entry of the menu

timeout -k 2 10 dmesg > $W/dmesg; : > $W/content; : > $W/class
set -- $CF/items/*/item; [ -f "$1" ] || shift; say "steps $(($# + 12))"
part 60 "RobustBoot" p_rb
grep -q ' /cache ' $W/mounts || { part 60 "RobustBoot's own storage" p_cache; [ ! -d $W/cf ] || CF=$W/cf; }
part 60 "Earlier jobs" p_jobs
part 30 "Processor, battery, memory" p_cpu
part 60 "Touch, keys, screen" p_screen
part 120 "Partitions" p_parts
part 120 "Storage and file systems" p_disk
part 90 "Wi-Fi, modem, sound" p_radio
part 120 "Hardware" p_hw
part 120 "Kept logs of earlier starts" p_logs
c=0; for i in $CF/items/*/item; do [ -f "$i" ] || continue; c=$((c + 1)); part 240 "System: $(sed -n 's/^name=//p' "$i" | head -1 | clean | tr -d '|' | cut -c1-40)" p_item "$i"; done
fact systems $c; [ $c -gt 0 ] || busy || part 120 "System of the phone" p_phone

step "Packing"; S=0; echo "packing" > $W/at
fact skipped "$(cut -d'(' -f1 $W/skipped 2>/dev/null | sed 's/ *$//' | tr '\n' ';')"; awk '/^== /{h = $0; next} !s[h $0]++ {if (h != p) print h; p = h; print}' $W/errors | head -n 400 | put robustboot/report-errors.txt
{ echo "RobustBoot report: RobustBoot ${rbv:-?}, Linux $(uname -r), $(opt DEVICE_NAME)"; echo; cat "$R/facts.txt"
  [ ! -s $W/skipped ] || { echo; echo "NOT COLLECTED: these parts hung or failed"; sed 's/^/- /' $W/skipped; }
  [ ! -s $W/nothing ] || { echo; echo "LOOKED FOR, NOTHING THERE"; sort -u $W/nothing | while read -r x; do [ -e "$R/$x" ] || printf '%s ' "$x"; done; echo; }
  echo; echo "LEFT OUT ON PURPOSE"
  echo "- Wi-Fi names and passwords, network and Bluetooth addresses, everything of the telephone and account services"
  echo "- serial numbers, IMEI, telephone numbers, mail addresses, location"
  echo "- the screen lock, PIN and keys; files and their names, apps, messages and notifications"
  echo "- what is in modemst1, modemst2, fsg, fsc and persist (only whether they are empty, and names and sizes)"
  echo "The texts were searched for these by patterns. Look through them before you pass the file on, if you want to be sure."
  echo; echo "No partition was changed. The zip is the only thing written to a storage."; } > "$R/summary.txt"   # (every fact went through clean already)
(cd "$R" && find . -type f ! -name status | sort | sed 's,^\./,,' | while read -r f; do echo "file $(stat -c %s "$f") $f"; done) > $W/files; cat $W/files >> "$R/status"
ln -s "$R" $W/RobustBoot-report
# a zip; if that fails a .tar.gz by another program; if that fails too, the texts stay in the folder for adb
ext=zip; timeout 120 sh -c 'cd "$1" && bsdtar --format zip -L --exclude status -cf out.zip RobustBoot-report && bsdtar -tf out.zip > /dev/null' - $W ||
    { ext=tar.gz; rm -f $W/out.zip; timeout 120 $BB tar -czhf $W/out.zip -C $W RobustBoot-report && $BB tar -tzf $W/out.zip > /dev/null || { say "nosave The file could not be packed."; say "done"; exit 0; }; }
kb=$(($(stat -c %s $W/out.zip) / 1024 + 1)); sum=$(sha256sum < $W/out.zip); why=""
try() {   # name, folder: the zip there, read back
    [ -n "$2" ] && [ -d "$2" ] || { why="$why $1: not there."; return 1; }
    mp=$(df -P "$2" 2>/dev/null | awk 'NR > 1 {print $NF; exit}'); fr=$(df -Pk "$2" 2>/dev/null | awk 'NR > 1 {print $(NF - 2); exit}')
    case $mp in /|/tmp|/mnt|"") why="$why $1: not there."; return 1 ;; esac
    [ "${fr:-0}" -gt $((kb + 1024)) ] || { why="$why $1: full."; return 1; }
    i=1; while [ -e "$2/RobustBoot-report-$i.$ext" ]; do i=$((i + 1)); done; o="$2/RobustBoot-report-$i.$ext"
    if timeout -k 3 60 $BB dd if=$W/out.zip of="$o" bs=65536 conv=fsync && [ "$(sha256sum < "$o")" = "$sum" ]; then
        chmod 664 "$o" 2>/dev/null; chown "$(stat -c %u:%g "$2")" "$o" 2>/dev/null; sync; say "saved $kb ${o##*/}|$1"; return 0
    fi
    rm -f "$o"; why="$why $1: cannot be written to."; return 1   # the half one just written
}
try "SD card" "$(opt STORAGE_SD)" || try "internal storage" "$(opt STORAGE_INTERNAL)" || try "USB drive" "$(opt STORAGE_USB)" || say "nosave$why"
say "done"
