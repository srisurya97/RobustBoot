#!/system/bin/sh
# Under busybox's shell: Android's sh (mksh) counts in 32 bits here, so any size over 2 GiB came out wrong
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# Started by RobustBoot's init (core/init/inittab) once the system start is done (rb-init.sh). The display, touch and
# SD card values come from the phone's profile (/rb/device.env: rb-init.sh picked it for this phone).
export PATH=/system/bin:/rb/bin
dv() { sed -n "s/^$1=//p" /rb/device.env | tr -d '"'; }
FB=$(dv DISPLAY_DEVICE); FBF=$(dv DISPLAY_PIXEL_FORMAT); SD=$(dv STORAGE_SD); TOUCH=$(dv INPUT_TOUCH_NAME)
UP=""; case " $(cat /proc/cmdline) " in *" rb.slot=boot "*) UP=--power-up ;; esac
ST=/tmp/rb-start.status; SL=/tmp/rb-start.log
slog() { read -r up _ < /proc/uptime; echo "[$up] $*" >> $SL; }   # the splash shows the newest lines
export RB_START=1
read -r up _ < /proc/uptime; echo "[$up] kernel and RobustBoot's init done" > $SL
echo "5 starting" > $ST
# Another recovery, or an installer, may have left "boot-recovery" in the bootloader message (misc): every restart
# (power off and on too) would then start recovery again. Only the command and recovery fields (bytes 0-31, 64-831).
MISC=/dev/block/by-name/misc
if [ -b $MISC ] && [ "$(/rb/bin/busybox dd if=$MISC bs=13 count=1 2>/dev/null)" = "boot-recovery" ]; then
    /rb/bin/busybox dd if=/dev/zero of=$MISC bs=32 count=1 conv=notrunc,fsync 2>/dev/null
    /rb/bin/busybox dd if=/dev/zero of=$MISC bs=64 seek=1 count=12 conv=notrunc,fsync 2>/dev/null
    slog "bootloader message cleared: the next restart starts boot, not recovery"
fi
# "adb reboot fastboot" (Android's, or ours: rb-props): recovery is to come up with fastboot on
if [ -b $MISC ] && [ "$(/rb/bin/busybox dd if=$MISC bs=13 count=1 2>/dev/null)" = "boot-fastboot" ]; then
    /rb/bin/busybox dd if=/dev/zero of=$MISC bs=32 count=1 conv=notrunc,fsync 2>/dev/null
    : > /tmp/rb-want-fastboot; slog "fastboot was asked for"
    # before anything else that takes its time (the unlock of /data waits for it below)
    ( i=0; while [ $i -lt 60 ] && [ -z "$(cat /config/usb_gadget/g1/UDC 2>/dev/null)" ]; do sleep 0.5; i=$((i + 1)); done
      sh /system/bin/rb-do.sh fastbootd on >/dev/null 2>&1; slog "fastboot: $(tail -1 /tmp/rb-op.status)" ) &
    FBP=$!
fi
echo "15 starting RobustBoot" > $ST
slog "CPU: $(cat /sys/devices/system/cpu/online) online"   # (rb-init.sh: every core, ondemand)
# /cache first: the splash is drawn in the accent saved there
B=/rb/bin
if ! grep -q " /cache " /proc/mounts && [ -e /dev/block/by-name/cache ]; then
    mkdir -p /cache; mount -t "$($B/blkid -o value -s TYPE /dev/block/by-name/cache)" /dev/block/by-name/cache /cache && slog "/cache mounted"
fi
sh /system/bin/rb-clock.sh load
# The log of the kernel that ran before this start (pstore, in RAM: the next start overwrites it) is kept in /cache, the
# newest 8: a kernel that does not start, however often the phone restarts, leaves its last words here (Logs)
sh /system/bin/rb-crashlog.sh >> $SL 2>&1
. /system/bin/rb-kernel.sh
k_console_off
S="--fb $FB --fb-format $FBF"
/system/bin/rb-ui --model /rb/model.txt $S --splash >> /tmp/rb-ui.log 2>&1 &
SPLASH=$!
# A system was chosen in the start before this one, which was not fresh (/data unlocked, or Wi-Fi on): it starts now,
# before anything is turned on (rb-kexec-boot.sh). Read once: if it cannot, the menu says so and waits.
K=/cache/robustboot
if [ -s $K/start-next ]; then
    nx=$(cat $K/start-next); rm -f $K/start-next; sync
    nm=$(sed -n 's/^name=//p' "$(dirname "$nx")/item" 2>/dev/null)
    slog "starting ${nm:-$nx}"; echo "60 starting ${nm:-the system}" > $ST
    sh /system/bin/rb-kexec-boot.sh "$nx"
    slog "not started: $(sed -n 's/^fail //p' /tmp/rb-boot.status | tail -1)"
    echo "${nm:-$nx}" > /tmp/rb-launch-failed
# The system started last: back within two minutes is not a start that worked. Then nothing starts by itself, so a system
# that cannot start does not restart the phone for ever.
elif [ -s $K/last-start ]; then
    read -r t0 nm < $K/last-start; t1=$(cat /sys/class/rtc/rtc0/since_epoch 2>/dev/null)
    case "$t0$t1" in *[!0-9]*|"") ;; *)
        # a restart somebody asked for (Android's power menu, adb reboot) is no failure: the kept log's last line says so
        if grep -qE "last kernel's log kept.*with command '(userrequested|shell|adb)" $SL; then slog "$nm was restarted by its user"
        elif [ $((t1 - t0)) -ge 0 ] && [ $((t1 - t0)) -lt 120 ]; then
            echo "$nm" > /tmp/rb-launch-failed; slog "$nm was started $((t1 - t0)) s ago: no countdown"; fi ;;
    esac
fi
[ -e $K/last-start ] && { rm -f $K/last-start; sync; }
# 3. the SD card (the MMC disk whose type is SD; its first partition), after the write guard
# the kernel write guard again, now that /cache says which partitions RobustBoot made (rb-part-class.sh)
slog "$(sh /system/bin/rb-part-class.sh --apply)"

# Remembered Wi-Fi / wireless adb across a reboot or power cycle (Settings > Remember, default on). rb-ui writes these
# to settings.conf (key=value) on /cache when the user turns them on; here we bring them back before the UI appears.
# adbd has no key check, so a remembered peer reconnects on its own. Both are off again the moment Remember is off.
CONF=/cache/robustboot/settings.conf
sget() { [ -f "$CONF" ] && sed -n "s/^$1=//p" "$CONF" | tail -1; }
if [ "$(sget remember)" != 0 ]; then
    rport=$(sget adb_wireless_port)
    if [ -n "$rport" ] && [ "$rport" -gt 0 ] 2>/dev/null; then
        /rb/bin/rb-props set service.adb.tcp.port "$rport"
        slog "remembered wireless adb: bringing up on $rport"
        # The boot-time adbd is still starting and has read the old port (0); a restart now would find no process
        # to kill (race). So, in the background, keep restarting adbd (each respawn reads the port set above) until
        # it is actually listening on TCP, then stop. Checking first means we never kill a good listener.
        P=$(printf '%04X' "$rport")
        ( listening() { awk -v p=":$P" '$2 ~ (p"$") && $4=="0A"{f=1} END{exit !f}' /proc/net/tcp /proc/net/tcp6 2>/dev/null; }
          # The boot-time adbd read the old port (0) and the USB gadget attach is slow on santoni (~15 s of UDC
          # retries). Wait for adbd to exist, then restart it ONCE so it re-reads the port set above, then wait
          # patiently for its TCP socket: killing it repeatedly only interrupts bring-up and keeps port 5555 in
          # TIME_WAIT so the next bind fails. One gentle re-kick at 25 s covers a stuck attempt.
          j=0; while [ $j -lt 20 ] && ! pidof adbd >/dev/null 2>&1; do sleep 1; j=$((j + 1)); done
          /system/bin/setprop ctl.restart adbd           # setprop path = SIGTERM adbd; inittab respawns it, reading the port
          k=0; while [ $k -lt 45 ]; do
              listening && break
              [ $k = 25 ] && /system/bin/setprop ctl.restart adbd
              sleep 1; k=$((k + 1))
          done
          slog "remembered wireless adb: listening=$(listening && echo yes || echo no) after ${k}s" ) &
    fi
    if [ "$(sget wifi_on)" = 1 ]; then
        # At power-up only once the menu is left for RobustBoot (rb-ui's Home): a system starts from the menu, and with
        # Wi-Fi on RobustBoot would have to restart first
        [ -n "$UP" ] && slog "remembered Wi-Fi: on with RobustBoot's Home" || slog "remembered Wi-Fi: turning on"
        ( while [ -n "$UP" ] && [ ! -e /tmp/rb-home ]; do sleep 1; done
          sh /system/bin/rb-wifi.sh on >/dev/null 2>&1 ) &   # rejoins saved networks from /cache/robustboot/wifi/wpa.conf
    fi
fi

if ! grep -q " $SD " /proc/mounts; then
    echo "20 looking for the SD card" > $ST
    # the card slot is added late (rb-init.sh): give it up to 3 s to show a second MMC disk
    w=0; while [ $w -lt 15 ] && [ "$(ls -d /sys/block/mmcblk* 2>/dev/null | wc -l)" -lt 2 ]; do sleep 0.2; w=$((w + 1)); done
    for d in /sys/block/mmcblk*; do
        [ "$(cat $d/device/type 2>/dev/null)" = SD ] || continue
        n=$(basename $d); p=/dev/${n}p1; [ -e $p ] || p=/dev/$n   # devtmpfs nodes: there at once
        t=$($B/blkid -o value -s TYPE $p 2>/dev/null)
        k_card_fs "$t" && { mkdir -p $SD; k_mount $t $p $SD && slog "SD card: $p ($t) on $SD"; }
    done
fi
# 3b. Recovery: /data's metadata encryption is opened in the background (rb-do.sh unlock-data). Not from boot: there
#     the menu starts a system by kexec, which an unlock would turn into a restart.
if [ -z "$UP" ] && [ "$(k_unlock_mode)" != manual ] && [ -x /rb/unlock/rb-unlock-env.sh ] && ! grep -q " /data " /proc/mounts &&
   { [ -e /dev/block/by-name/userdata ] ||
     grep -lq '^uses=.*:meta' /cache/robustboot/items/*/item 2>/dev/null; }; then
    slog "unlocking /data in the background"
    touch /tmp/rb-unlocking   # rb-ui shows "Unlocking" while it is there
    ( [ -z "$FBP" ] || while kill -0 $FBP 2>/dev/null; do sleep 0.5; done
      sh /system/bin/rb-do.sh unlock-data >/dev/null 2>&1; rm -f /tmp/rb-unlocking; slog "/data: $(tail -1 /tmp/rb-op.status)" ) &
fi
# From boot too: files kept from a deleted system open with their own keys
if [ -n "$UP" ] && [ -n "$(sh /system/bin/rb-saved.sh list)" ]; then
    ( sh /system/bin/rb-do.sh open-saved >/dev/null 2>&1; slog "/data: $(tail -1 /tmp/rb-op.status)" ) &
fi
# 4. The model (what is on the phone now; falls back to the one in the image), then rb-ui in place of the splash.
#    If rb-ui ever exits (a crash), it is started again: at once the first times, then every 10 s (adb stays up
#    meanwhile, for a look at /tmp/rb-ui.log).
n=0
while :; do
    sh /system/bin/rb-model.sh > /tmp/rb-model.txt 2>/tmp/rb-model.err || cp /rb/model.txt /tmp/rb-model.txt
    if [ -n "$SPLASH" ]; then
        slog "ready"; echo "100 ready" > $ST; sleep 0.4   # the bar reaches the end before the home screen
        kill $SPLASH; wait $SPLASH 2>/dev/null; SPLASH=""
    fi
    unset RB_START
    # One core is enough for the screen (tools/device/bench-ui.sh: 60 frames a second); rb-do.sh turns all of them on
    # while it works (never lowered when started from boot: rb-cores.sh)
    [ -L /tmp/rb-op.lock ] || sh /system/bin/rb-cores.sh low
    /system/bin/rb-ui --model /tmp/rb-model.txt $S --touch-name "$TOUCH" $UP >> /tmp/rb-ui.log 2>&1
    echo "rb-ui exited with $?" >> /tmp/rb-ui.log
    UP=""; n=$((n + 1)); [ $n -lt 5 ] && sleep 1 || sleep 10
done
