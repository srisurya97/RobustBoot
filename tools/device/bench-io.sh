#!/rb/bin/busybox sh
# bench-io.sh: storage and memory speed under the running kernel, the same work on each (4.19 against mainline).
# Run in RobustBoot's shell: sh bench-io.sh > /tmp/bench.txt. About 3 minutes. Writes only to /cache/rb-bench and /tmp
# (removed after); partitions are only read. Every core on, full speed; three runs, the middle one counts.
B=/rb/bin/busybox; T=/cache/rb-bench; M=/tmp/rb-bench-m
sh /system/bin/rb-cores.sh all >/dev/null 2>&1
for p in /sys/devices/system/cpu/cpufreq/policy*; do echo $(cat $p/scaling_governor) > /tmp/gov.$(basename $p); echo performance > $p/scaling_governor; done
up() { read -r u _ < /proc/uptime; echo "${u%.*}${u#*.}"; }          # hundredths of a second
drop() { sync; echo 3 > /proc/sys/vm/drop_caches; }
run() {   # name, amount, unit, command: the middle of three, as amount per second (amount 0: milliseconds)
    n=$1 a=$2 q=$3; shift 3; r=""
    for i in 1 2 3; do [ -n "$PRE" ] && eval "$PRE"; s=$(up); eval "$@" >/dev/null 2>&1 || r="$r FAIL"; r="$r $(( $(up) - s ))"; done
    t=$(for x in $r; do echo $x; done | sort -n | sed -n 2p); [ "$t" -gt 0 ] 2>/dev/null || t=1
    if [ $a = 0 ]; then echo "$n|$((t * 10))|ms|$r"; else echo "$n|$((a * 100 / t))|$q|$r"; fi
}
echo "kernel|$(uname -r)|"; mkdir -p $T $M
D=/dev/block/by-name/system   # only read; the card: the MMC disk whose type is SD
SD=""; for d in /sys/block/mmcblk*; do [ "$(cat $d/device/type 2>/dev/null)" = SD ] && SD=/dev/block/$(basename $d); done
PRE=drop
run "eMMC read" 512 MB/s "$B dd if=$D of=/dev/null bs=1M count=512"
[ -n "$SD" ] && run "SD card read" 64 MB/s "$B dd if=$SD of=/dev/null bs=1M count=64"
run "eMMC random read, 4 KiB x 2000" 2000 per-s "i=0; while [ \$i -lt 40 ]; do $B dd if=$D of=/dev/null bs=4k count=50 skip=\$((i * 13001)); i=\$((i + 1)); done"
$B dd if=$D of=$M/f bs=1M count=128 2>/dev/null
PRE="rm -f $T/f; drop"
run "write to /cache (ext4), synced" 128 MB/s "$B dd if=$M/f of=$T/f bs=1M conv=fsync"
PRE="drop"
run "read from /cache (ext4)" 128 MB/s "$B dd if=$T/f of=/dev/null bs=1M"
PRE="rm -rf $T/s; drop"
run "1500 small files made, synced" 0 - "mkdir $T/s; i=0; while [ \$i -lt 1500 ]; do echo \$i > $T/s/\$i; i=\$((i + 1)); done; sync"
PRE="drop"
run "1500 small files listed and read" 0 - "cat $T/s/*"
PRE="sync"
run "1500 small files deleted" 0 - "rm -rf $T/s.\$i; cp -a $T/s $T/s.\$i; rm -rf $T/s.\$i; sync"
PRE="rm -f $M/g"
run "memory: copy a file in RAM" 128 MB/s "$B dd if=$M/f of=$M/g bs=1M"
PRE=""
run "memory: clear" 2048 MB/s "$B dd if=/dev/zero of=/dev/null bs=1M count=2048"
run "memory: read from the cache" 512 MB/s "for k in 1 2 3 4; do $B dd if=$M/f of=/dev/null bs=1M; done"
run "sha256" 1024 MB/s "for k in 1 2 3 4 5 6 7 8; do sha256sum $M/f; done"
run "start a program x 300" 0 - "i=0; while [ \$i -lt 300 ]; do $B true; i=\$((i + 1)); done"
run "gzip -1, 8 at once" 256 MB/s "for k in 1 2 3 4 5 6 7 8; do $B head -c 33554432 $M/f | $B gzip -1 > /dev/null & done; wait"
echo "RAM free after|$(awk '/MemAvailable/ {print int($2 / 1024)}' /proc/meminfo)|MB|"
echo "kernel and its tables|$(awk '/MemTotal/ {print int($2 / 1024)}' /proc/meminfo)|MB usable|"
rm -rf $T $M
for p in /sys/devices/system/cpu/cpufreq/policy*; do cat /tmp/gov.$(basename $p) > $p/scaling_governor; done
