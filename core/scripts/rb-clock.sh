#!/system/bin/sh
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# rb-clock.sh: the right date and time. The phone's clock chip only counts seconds from its own zero and nobody but its
# firmware may set it, so what is kept is the difference to the real time (Android does the same, in files of its own).
#   rb-clock.sh load             at the start: the chip's count + the difference kept in /cache
#   rb-clock.sh sync [server]    over the network (NTP), once Wi-Fi has an address; the difference is kept when it changed
B=/rb/bin/busybox; F=/cache/robustboot/clock; L=/tmp/rb-clock.log
rtc() { cat /sys/class/rtc/rtc0/since_epoch 2>/dev/null; }
sane() { [ "$1" -gt 1790000000 ] && [ "$1" -lt 2600000000 ]; }   # later than this was written, before 2052
case $1 in
load)
    r=$(rtc); { read -r o < $F; } 2>/dev/null
    case "$r:$o" in :*|*:|*[!0-9:-]*) exit 0 ;; esac
    sane $((r + o)) && $B date -u -s @$((r + o)) >/dev/null && echo "from the clock chip: $(date)" >> $L ;;
sync)
    mkdir /tmp/rb-clock.lock 2>/dev/null || exit 0
    trap 'rmdir /tmp/rb-clock.lock' EXIT
    for s in $2 pool.ntp.org time.android.com; do
        $B timeout 15 $B ntpd -n -q -p $s >> $L 2>&1 || continue   # no answer: the clock is still what it was
        t=$($B date +%s); sane $t || continue
        r=$(rtc); [ -n "$r" ] || exit 0
        n=$((t - r)); { read -r o < $F; } 2>/dev/null; case "$o" in ''|*[!0-9-]*) o=0 ;; esac
        d=$((n - o)); [ $d -lt 0 ] && d=$((-d))
        # written only when it changed: this is flash
        [ $d -le 2 ] || { mkdir -p /cache/robustboot; echo $n > $F.new && mv $F.new $F; }
        echo "from $s: $(date)" >> $L; exit 0
    done ;;
*) echo "usage: rb-clock.sh load | sync [server]"; exit 2 ;;
esac
