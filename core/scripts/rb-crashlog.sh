#!/system/bin/sh
# rb-crashlog.sh: keep what pstore holds from the kernel that ran before this start: /cache/robustboot/kernel-logs/
# <number>-<kernel version>.txt.gz: the newest 8 that
# stopped by themselves and the newest 2 that somebody restarted (-restart). RobustBoot's own runs only when they crashed. Run once per start (rb-ui-start.sh).
P=/sys/fs/pstore; D=/cache/robustboot/kernel-logs; BB=/rb/bin/busybox
grep -q " /cache " /proc/mounts || exit 0
c=$(ls $P/console-ramoops* 2>/dev/null | head -1); [ -s "$c" ] || exit 0
v=$(grep -aom1 'Linux version [^ ]*' "$c" | cut -d' ' -f3)
# RobustBoot itself, not a system whose kernel has its name in the version too: that one names the disk it starts from
own=""; case "$v" in *RobustBoot*) grep -am1 'Kernel command line:' "$c" | grep -q ' root=' || own=1 ;; "") v=unknown ;; esac
grep -aq 'robustboot: RobustBoot runs' "$c" && own=1
# a system was started and the log in memory is still RobustBoot's: that kernel stopped before it could write one
x=$(sed -n 's/.*robustboot: starts //p' "$c" | tail -1)
[ -z "$own" ] || [ -z "$x" ] || { mkdir -p $D; echo "$(date '+%Y-%m-%d %H:%M') UTC|$x" > ${D%/*}/no-log; echo "$x left no log"; }
n=$(ls $D 2>/dev/null | sed -n 's/^\([0-9]*\)-.*/\1/p' | sort -n | tail -1)
n=$(printf '%04d' $(( $(echo "${n:-0}" | sed 's/^0*//;s/^$/0/') + 1 )))
end="stopped without a word (crash, watchdog or power)"; k=""
# (only its own console says how it ended: dmesg-ramoops can still hold an older crash)
r=$(tail -c 4000 "$c" | grep -ao 'reboot: .*' | tail -1)
if [ -n "$r" ]; then
    end=$r
    # asked for by somebody; anything else ("bpfloader-failed", "init_user0_failed") is Android giving up on the kernel
    echo "$r" | grep -qE "^reboot: (Power down|Restarting system( with command '(reboot,)?(recovery|bootloader|fastboot|edl|shell|adb|userrequested[^']*)?')?) *$" && k=-restart
elif tail -c 60000 "$c" | grep -aqE 'Kernel panic|Unable to handle kernel|Internal error: |kernel BUG at'; then end="kernel panic"; fi
[ -z "$own" ] || [ "$end" = "kernel panic" ] || exit 0
mkdir -p $D; [ -n "$own" ] || rm -f ${D%/*}/no-log
f=$D/$n-$(echo "$v" | tr -c 'A-Za-z0-9._\n-' _ | cut -c1-70)$k.txt.gz
{ echo "# kernel: $v"; echo "# ended: $end"; [ "$(date +%Y)" -gt 2020 ] && echo "# saved: $(date '+%Y-%m-%d %H:%M') UTC"
  for x in "$c" $P/dmesg-ramoops* $P/pmsg-ramoops*; do [ -s "$x" ] && { echo; echo "===== ${x##*/}"
      # pmsg: Android's own log until the restart, without private data. Other systems leave nothing there
      case $x in */pmsg*) /rb/bin/rb-show android-log < "$x" | sh /system/bin/rb-alog.sh lines; continue ;; esac; tr -cd "\\11\\12\\40-\\176" < "$x"; }; done; } | $BB gzip > $f.new && mv $f.new $f && sync &&
    rm -f $P/dmesg-ramoops*   # a crash is kept once: it stays in that memory until it is removed, start after start
read -r up _ < /proc/uptime; echo "[$up] last kernel's log kept: ${f##*/}, $end"
ls $D/*.gz | grep -v -- '-restart.txt.gz$' | sort | head -n -8 | while read -r o; do rm -f "$o"; done
ls $D/*.gz | grep -- '-restart.txt.gz$' | sort | head -n -2 | while read -r o; do rm -f "$o"; done
