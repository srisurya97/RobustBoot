#!/system/bin/sh
# rb-alog.sh: Android's own log without private data, for everything that is kept or handed on.
#   rb-alog.sh lines [names] < log     lines "day time uid pid tid level tag: words" (rb-show android-log) come in and go on:
#       its system's; apps' (user id 10000 and more) only when they died; nothing of telephone, place and Bluetooth; of
#       networks only what failed, and the names of networks the log says are taken out everywhere. They go to the file "names"
#   rb-alog.sh kept <file.gz> [names]  a log of /cache/robustboot/kernel-logs as text, its Android part like that. Builds before
#       0.7.4-dev5 kept that part as raw bytes with everything in it: left out
W=$(mktemp -d /tmp/.rb-alog.XXXXXX) || exit 1; trap 'rm -rf "$W"' EXIT; trap 'exit 1' INT TERM HUP
lines() {
    awk -v q=$W/names '
        !/^[0-9-]+ [0-9:.]+ +[0-9]+ +[0-9]+ +[0-9]+ [VDIWEF] / { next }
        { died = $6 == "F" || $7 == "AndroidRuntime:"; net = tolower($7) ~ /wifi|wlan|supplicant|hostapd|network|connectivity|dhcp|ipclient|netd|tether|p2p|dns|resolv/ }
        /"/ && (tolower($7) ~ /wifi|wlan|supplicant|hostapd/ || tolower($0) ~ /ssid/) {
            l = $0; gsub(/""+/, "\"", l); n = split(l, x, "\""); if (n % 2) for (i = 2; i <= n; i += 2) if (length(x[i]) > 3 && length(x[i]) < 33 && x[i] ~ /^[^ ].*[^ ]$/) print x[i] > q }
        $3 >= 10000 && !died { next }
        $3 == 1001 || $3 == 1002 || $3 == 1021 || $3 == 1073 || tolower($7) ~ /bluetooth|^bt_|^bta|lowi|gnss|gps|locat|geofenc|satellite|carrier|telephony|telecom|ims|sim|phone|account|clipboard|notification|contact/ { if (!died) next }
        tolower($0) ~ /ssid/ || (net && $6 != "E" && !died) { next }
        { print }' > $W/out
    touch $W/names; sort -u $W/names > $W/n; [ -z "$1" ] || cat $W/n >> "$1"
    sed 's/[^A-Za-z0-9 _-]/./g; s/.*/s,(^|[^A-Za-z0-9])&($|[^A-Za-z0-9]),\1(Wi-Fi name removed)\2,g/' $W/n > $W/s
    cat >> $W/s <<'E'
s/([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}/(address removed)/g
s/(^|[^0-9.])([1-9][0-9]{0,2}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3})($|[^0-9.])/\1(address removed)\3/g
s/(^|[^0-9a-z])(fe80|fd[0-9a-f]{2}|2[0-9a-f]{3}):[0-9a-f:]{4,}/\1(address removed)/Ig
E
    sed -E -f $W/s $W/out
}
case $1 in
lines) lines "$2" ;;
kept) gunzip -c "$2" > $W/all; r=$?; sed '/^===== pmsg/,$d' $W/all; sed '1,/^===== pmsg/d' $W/all | lines "$3" > $W/al; [ ! -s $W/al ] || { echo "===== pmsg: Android's own log"; cat $W/al; }; exit $r ;;
*) echo "rb-alog.sh lines [names] | kept <file.gz> [names]" >&2; exit 2 ;;
esac
