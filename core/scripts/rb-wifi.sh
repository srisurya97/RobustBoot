#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here, so any size over 2 GiB came out wrong
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# Wi-Fi in RobustBoot: the chip started the way its OS starts it, wpa_supplicant (rb-tools) for joining, busybox
# udhcpc for an address. rb-ui runs each command in the background and reads the state files.
#   rb-wifi.sh on                  start the chip and wpa_supplicant (saved networks join by themselves)
#   rb-wifi.sh off                 stop wpa_supplicant, take the interface down
#   rb-wifi.sh scan                scan; results in /tmp/rb-wifi.scan: <signal dBm>|<lock: 1/0>|<ssid>, strongest first
#   rb-wifi.sh connect <ssid> [password]   join (and save) a network, then get an address
#   rb-wifi.sh forget <ssid>       remove a saved network
#   rb-wifi.sh status              refresh /tmp/rb-wifi.state
# State: /tmp/rb-wifi.state, one line: off | starting | on | connecting <ssid> | connected <ssid>|<ip>
#        | nojoin <why> (on, that network not joined) | fail <why> (Wi-Fi could not start)
# Saved networks: /cache/robustboot/wifi/wpa.conf (mode 600; it holds the passwords, like Android's own).
# How the chip starts comes from the device profile (WIFI_* in /rb/device.env):
#   WIFI_DRIVER=pronto   Qualcomm WCNSS (pronto): firmware from the modem partition, calibration (NV) from persist,
#                        its .ini from vendor (or the copy in /rb/wifi); open /dev/wcnss_wlan, write "sta" to fwpath.
#   WIFI_IFACE           the interface (wlan0)
B=/rb/bin
. /rb/device.env
IF=${WIFI_IFACE:-wlan0}
ST=/tmp/rb-wifi.state
CONF_DIR=/cache/robustboot/wifi
CONF=$CONF_DIR/wpa.conf
CTRL=/tmp/rb-wpa
LOG=/tmp/rb-wifi.log; WLOG=/tmp/rb-wpa.log   # wpa_supplicant's own events (-f)
FW=/tmp/rb-fw
BYNAME=${BYNAME:-/dev/block/by-name}

state() { echo "$*" > $ST.new; mv $ST.new $ST; echo "state: $*" >> $LOG; }
fail() { state "fail $*"; exit 1; }
nojoin() { state "nojoin $*"; exit 1; }   # Wi-Fi stays on: only this network was not joined
cli() { $B/wpa_cli -p $CTRL -i $IF "$@" 2>>$LOG; }
up() { [ -e /sys/class/net/$IF ]; }
wpa_running() { [ -S $CTRL/$IF ] && cli ping 2>/dev/null | grep -q PONG; }

# ---- the chip ----
mount_ro() {   # partition dir: read-only, only to copy firmware files out (persist holds identity: never written)
    # ext4 with noload: the write guard keeps persist read-only in the kernel, and a journal that needs replaying
    # would otherwise stop even a read-only mount (no calibration then: the radio still works, but badly)
    mkdir -p $2
    grep -q " $2 " /proc/mounts || mount -t ext4 -o ro,noload $BYNAME/$1 $2 2>>$LOG || mount -o ro $BYNAME/$1 $2 2>>$LOG ||
        mount -t vfat -o ro $BYNAME/$1 $2 2>>$LOG
}
start_pronto() {
    mkdir -p $FW/fw/wlan/prima $FW/fw/image
    mount_ro ${WIFI_FW_MODEM:-modem} $FW/modem || fail "cannot read the modem partition (firmware)"
    mount_ro ${WIFI_FW_PERSIST:-persist} $FW/persist || echo "no persist: no calibration" >> $LOG
    for f in $FW/modem/image/wcnss.* $FW/modem/IMAGE/wcnss.*; do
        [ -e "$f" ] && ln -sf "$f" $FW/fw/$(basename $f | tr 'A-Z' 'a-z') && ln -sf "$f" $FW/fw/image/$(basename $f | tr 'A-Z' 'a-z')
    done
    ls $FW/fw/wcnss.mdt >/dev/null 2>&1 || fail "no Wi-Fi firmware (wcnss) on the modem partition"
    for f in WCNSS_qcom_wlan_nv.bin WCNSS_wlan_dictionary.dat; do
        [ -e $FW/persist/$f ] && cp $FW/persist/$f $FW/fw/wlan/prima/
    done
    v=""   # the configuration file: from the installed system's vendor, else RobustBoot's own copy
    for d in /dev/block/mapper/vendor /dev/block/mapper/vendor_a; do
        [ -e $d ] && { mkdir -p $FW/vendor; grep -q " $FW/vendor " /proc/mounts || mount -o ro $d $FW/vendor 2>>$LOG; v=$FW/vendor; break; }
    done
    for f in WCNSS_qcom_cfg.ini WCNSS_cfg.dat; do
        for src in $v/etc/wifi/$f $v/firmware/wlan/prima/$f /rb/wifi/$f; do
            [ -f "$src" ] && { cp "$src" $FW/fw/wlan/prima/$f; break; }
        done
    done
    echo -n $FW/fw > /sys/module/firmware_class/parameters/path
    if [ ! -e /dev/wcnss_wlan ]; then   # a mainline kernel: the core is a remoteproc, the driver (wcn36xx) follows it
        for r in /sys/class/remoteproc/*; do
            case "$(cat $r/firmware 2>/dev/null)" in wcnss*) ;; *) continue ;; esac
            [ "$(cat $r/state)" = running ] || echo start > $r/state 2>>$LOG || fail "the Wi-Fi core did not start"
            return
        done
        fail "this kernel has no driver for the Wi-Fi core"
    fi
    # Opening the control node boots the WCNSS core (its firmware); the driver starts when fwpath is written
    ( exec 3<>/dev/wcnss_wlan; sleep 4 ) 2>>$LOG &
    sleep 1
    echo sta > /sys/module/wlan/parameters/fwpath 2>>$LOG
}

# The interface's address. Android kernels' driver finds it by itself: it is kept in $CONF_DIR/address. Mainline's gets
# none from this bootloader (all zeros, and the interface does not start): it is given the kept one, so the router
# knows the phone again, or else a fixed one made from the serial number (02: = given locally, not by a maker).
own_address() {
    a=$(cat /sys/class/net/$IF/address 2>/dev/null)
    case $a in
    00:00:00:00:00:00)
        a=$(cat $CONF_DIR/address 2>/dev/null)
        [ -n "$a" ] || a=$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^androidboot.serialno=//p' | $B/busybox sha256sum |
                           sed -E 's/^(..)(..)(..)(..)(..).*/02:\1:\2:\3:\4:\5/')
        $B/busybox ifconfig $IF hw ether $a 2>>$LOG || fail "cannot give $IF an address" ;;
    ??:??:??:??:??:??) [ "$(cat $CONF_DIR/address 2>/dev/null)" = "$a" ] || echo "$a" > $CONF_DIR/address ;;
    esac
}

op_on() {
    wpa_running && { op_status; return; }
    state starting
    : > $LOG
    if ! up; then
        case ${WIFI_DRIVER:-} in
        pronto) start_pronto ;;
        "") fail "this phone's Wi-Fi is not set up in RobustBoot" ;;
        *) fail "unknown Wi-Fi driver $WIFI_DRIVER" ;;
        esac
        i=0; while ! up && [ $i -lt 30 ]; do sleep 0.5; i=$((i + 1)); done
        up || fail "the Wi-Fi chip did not start (see /tmp/rb-wifi.log)"
    fi
    mkdir -p $CONF_DIR $CTRL; chmod 700 $CONF_DIR
    own_address
    $B/busybox ifconfig $IF up || fail "cannot bring $IF up"
    [ -f $CONF ] || printf 'ctrl_interface=%s\nupdate_config=1\nap_scan=1\n' $CTRL > $CONF
    chmod 600 $CONF
    $B/wpa_supplicant -B -i $IF -D nl80211 -c $CONF -C $CTRL -f $WLOG >> $LOG 2>&1 || fail "wpa_supplicant did not start"
    i=0; while ! wpa_running && [ $i -lt 20 ]; do sleep 0.25; i=$((i + 1)); done
    wpa_running || fail "wpa_supplicant does not answer"
    state on
    # whenever it joins or leaves a network, however late or by itself: an address, and the state (the event command)
    printf '#!/system/bin/sh\nexec sh /system/bin/rb-wifi.sh event "$2"\n' > /tmp/rb-wifi-event.sh; chmod 755 /tmp/rb-wifi-event.sh
    $B/wpa_cli -p $CTRL -i $IF -B -a /tmp/rb-wifi-event.sh >> $LOG 2>&1
    op_scan
    # a saved network nearby joins by itself: wait a little for it
    i=0; while [ $i -lt 16 ]; do
        cli status | grep -q "^wpa_state=COMPLETED" && { dhcp && op_status; return; }
        sleep 0.5; i=$((i + 1))
    done
    op_status
}

op_event() {   # CONNECTED or DISCONNECTED, from wpa_cli
    case $1 in
    CONNECTED) dhcp ;;
    DISCONNECTED) $B/busybox killall udhcpc 2>/dev/null; $B/busybox ifconfig $IF 0.0.0.0 ;;
    esac
    grep -q '^connecting' $ST || op_status   # a join asked for on the screen tells its own end
}

op_off() {
    killall wpa_cli 2>/dev/null; $B/busybox killall wpa_cli 2>/dev/null
    wpa_running && cli terminate >/dev/null
    killall udhcpc 2>/dev/null; $B/busybox killall udhcpc 2>/dev/null
    up && $B/busybox ifconfig $IF down
    rm -f /tmp/rb-wifi.scan
    state off
}

op_scan() {
    wpa_running || return
    # results when the scan ends (wpa_supplicant's CTRL-EVENT-SCAN-RESULTS in its log), at most 10 s: a fixed 3 s
    # wait read a scan still in progress (passive channels take longer), so networks were missing
    ends() { _c=$(grep -c "CTRL-EVENT-SCAN-RESULTS" $WLOG 2>/dev/null); echo ${_c:-0}; }
    n0=$(ends)
    cli scan >/dev/null
    i=0; while [ "$(ends)" -le "$n0" ] && [ $i -lt 20 ]; do sleep 0.5; i=$((i + 1)); done
    # bssid freq signal flags ssid -> signal|locked|ssid, one per name (the strongest), strongest first
    cli scan_results | tail -n +2 | awk -F'\t' '$5 != "" { l = ($4 ~ /WPA|WEP|RSN/) ? 1 : 0
        if (!($5 in best) || $3 > best[$5]) { best[$5] = $3; lock[$5] = l } }
        END { for (s in best) print best[s] "|" lock[s] "|" s }' | sort -t'|' -k1,1nr > /tmp/rb-wifi.scan.new
    mv /tmp/rb-wifi.scan.new /tmp/rb-wifi.scan
}

dhcp() {   # an address on the joined network
    cat > /tmp/rb-udhcpc.sh <<'EOF'
#!/system/bin/sh
B=/rb/bin/busybox
case $1 in
bound|renew) $B ifconfig $interface $ip netmask ${subnet:-255.255.255.0}
             for r in $router; do $B route add default gw $r dev $interface 2>/dev/null; break; done
             for d in $dns; do setprop net.dns1 $d; break; done ;;
deconfig) $B ifconfig $interface 0.0.0.0 ;;
esac
EOF
    chmod 755 /tmp/rb-udhcpc.sh
    # one at a time: the join's own command and the event both ask; the second waits for the first's address
    if ! mkdir /tmp/rb-dhcp.lock 2>/dev/null; then
        i=0; while [ -d /tmp/rb-dhcp.lock ] && [ $i -lt 30 ]; do sleep 0.5; i=$((i + 1)); done
        [ -n "$(ip_of)" ] && return 0
        rmdir /tmp/rb-dhcp.lock 2>/dev/null; mkdir /tmp/rb-dhcp.lock 2>/dev/null
    fi
    $B/busybox killall udhcpc 2>/dev/null
    $B/busybox udhcpc -i $IF -s /tmp/rb-udhcpc.sh -t 5 -T 2 -A 5 -b -p /tmp/rb-udhcpc.pid >> $LOG 2>&1
    i=0; while [ -z "$(ip_of)" ] && [ $i -lt 20 ]; do sleep 0.5; i=$((i + 1)); done
    rmdir /tmp/rb-dhcp.lock 2>/dev/null
    [ -n "$(ip_of)" ]
}
ip_of() { $B/busybox ip -4 addr show $IF 2>/dev/null | sed -n 's/.*inet \([0-9.]*\).*/\1/p' | head -1; }

# a network's id in wpa_supplicant's list, by name
net_id() { cli list_networks | tail -n +2 | awk -F'\t' -v s="$1" '$2 == s { print $1; exit }'; }
quote() { printf '"%s"' "$1"; }

op_connect() {
    ssid=$1; pass=$2
    wpa_running || op_on
    wpa_running || exit 1   # op_on wrote why
    state "connecting $ssid"
    id=$(net_id "$ssid")
    if [ -z "$id" ] || [ -n "$pass" ]; then
        [ -n "$id" ] && cli remove_network $id >/dev/null
        id=$(cli add_network | tail -1)
        cli set_network $id ssid "$(quote "$ssid")" | grep -q OK || nojoin "bad network name"
        if [ -n "$pass" ]; then
            [ ${#pass} -ge 8 ] || nojoin "a WPA password has at least 8 characters"
            cli set_network $id psk "$(quote "$pass")" | grep -q OK || nojoin "the password was not accepted"
        else
            cli set_network $id key_mgmt NONE >/dev/null
        fi
    fi
    n0=$(wc -l < $WLOG 2>/dev/null || echo 0)   # its events from here on are this attempt's
    cli select_network $id >/dev/null
    i=0; while [ $i -lt 40 ]; do
        s=$(cli status | sed -n 's/^wpa_state=//p')
        [ "$s" = COMPLETED ] && break
        sleep 0.5; i=$((i + 1))
    done
    if [ "$s" != COMPLETED ]; then
        cli enable_network all >/dev/null
        case "$(tail -n +$((n0 + 1)) $WLOG)" in *WRONG_KEY*|*"may be incorrect"*) nojoin "wrong password" ;; esac
        nojoin "could not join $ssid"
    fi
    cli enable_network all >/dev/null   # select_network disabled the others: saved ones stay saved and usable
    cli save_config >/dev/null
    dhcp || nojoin "joined $ssid but got no address (DHCP)"
    op_status
}

op_forget() {
    wpa_running || exit 0
    id=$(net_id "$1"); [ -n "$id" ] && cli remove_network $id >/dev/null && cli save_config >/dev/null
    op_status
}

op_status() {
    if ! wpa_running; then [ -f $ST ] && grep -q "^fail" $ST || state off; return; fi
    s=$(cli status)
    ssid=$(echo "$s" | sed -n 's/^ssid=//p')
    if echo "$s" | grep -q "^wpa_state=COMPLETED"; then
        [ -n "$(ip_of)" ] || dhcp   # joined without an address: ask for one
        ip=$(ip_of); state "connected $ssid|${ip:-no address yet}"
    else state on; fi
}

case $1 in
on) op_on ;;
event) op_event "$2" ;;
off) op_off ;;
scan) op_scan; op_status ;;
connect) op_connect "$2" "$3" ;;
forget) op_forget "$2" ;;
status) op_status ;;
saved) wpa_running && cli list_networks | tail -n +2 | cut -f2 ;;
*) echo "usage: see the top of $0"; exit 2 ;;
esac
