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
echo "15 starting RobustBoot" > $ST
slog "CPU: $(cat /sys/devices/system/cpu/online) online"   # (rb-init.sh: every core, ondemand)
# /cache first: the splash is drawn in the accent saved there
B=/rb/bin
if ! grep -q " /cache " /proc/mounts && [ -e /dev/block/by-name/cache ]; then
    mkdir -p /cache; mount -t "$($B/blkid -o value -s TYPE /dev/block/by-name/cache)" /dev/block/by-name/cache /cache && slog "/cache mounted"
fi
# The log of the kernel that ran before this start (pstore, in RAM: the next start overwrites it) is kept in /cache, the
# newest 8: a kernel that does not start, however often the phone restarts, leaves its last words here (Logs)
sh /system/bin/rb-crashlog.sh >> $SL 2>&1
# A kernel with a text console (mainline) writes its messages over the picture: they stay in dmesg only
for v in /sys/class/vtconsole/vtcon*; do case "$(cat $v/name 2>/dev/null)" in *"frame buffer"*) echo 0 > $v/bind ;; esac; done
S="--fb $FB --fb-format $FBF"
/system/bin/rb-ui --model /rb/model.txt $S --splash >> /tmp/rb-ui.log 2>&1 &
SPLASH=$!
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
        sh /system/bin/rb-wifi.sh on >/dev/null 2>&1 &  # rejoins saved networks from /cache/robustboot/wifi/wpa.conf
        slog "remembered Wi-Fi: turning on"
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
        case $t in vfat|exfat|ext4|f2fs) mkdir -p $SD; mount -t $t $p $SD && slog "SD card: $p ($t) on $SD" ;; esac
    done
fi
# 3b. At power-up: recovery holds RobustBoot again. A launch from the boot menu leaves the started system's boot
#     image there (it starts from recovery); a system that fails and restarts would then come back to itself, never
#     to RobustBoot. So it is put back from boot (rb-do.sh rb-install-recovery: read back and compared), before the
#     menu, which may write recovery itself.
if [ -n "$UP" ] && [ -e /dev/block/by-name/recovery ] && [ -f /rb/own-cmdline.txt ]; then
    R=$(readlink -f /dev/block/by-name/recovery)
    rc=$({ $B/busybox dd if=$R bs=1 skip=64 count=512; $B/busybox dd if=$R bs=1 skip=608 count=1024; } 2>/dev/null | tr -d '\000')
    case " $rc " in *" rdinit=/rb1/start "*)   # the launch image is still there: that system never reached its /init
        echo "$(cat /cache/robustboot/last-launch 2>/dev/null)" > /tmp/rb-launch-failed
        slog "the last system started ($(cat /tmp/rb-launch-failed)) did not get as far as its start: no countdown" ;;
    esac
    if [ "$rc" != "$(cat /rb/own-cmdline.txt)" ]; then
        echo "30 putting RobustBoot back into recovery" > $ST
        slog "recovery holds another system's boot image (a launch): RobustBoot is put back there"
        if sh /system/bin/rb-do.sh rb-install-recovery >/dev/null 2>&1; then slog "recovery holds RobustBoot again"
        else slog "could not put RobustBoot back into recovery: $(tail -1 /tmp/rb-op.status)"; fi
    fi
fi
# 3c. Recovery: /data's metadata encryption is opened in the background (rb-do.sh unlock-data). Not from boot: there
#     the menu starts a system by kexec, which an unlock would turn into a restart.
if [ -z "$UP" ] && ! grep -q "rb.unlock=manual" /proc/cmdline && [ -x /rb/unlock/rb-unlock-env.sh ] && ! grep -q " /data " /proc/mounts &&
   { [ -e /dev/block/by-name/userdata ] ||
     grep -lq '^uses=.*:meta' /cache/robustboot/items/*/item 2>/dev/null; }; then
    slog "unlocking /data in the background"
    touch /tmp/rb-unlocking   # rb-ui shows "Unlocking" while it is there
    ( sh /system/bin/rb-do.sh unlock-data >/dev/null 2>&1; rm -f /tmp/rb-unlocking; slog "/data: $(tail -1 /tmp/rb-op.status)" ) &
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
