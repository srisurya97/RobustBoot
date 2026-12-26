# rb-kernel.sh: what differs between the kernels RobustBoot runs on, all of it, in one place. Sourced (busybox sh and
# mksh), never run. The other scripts call these and know nothing of kernels.
#   Android kernels (4.19 of the releases)      vendor drivers with their own device nodes and switches
#   mainline Linux  (docs/kernel/MAINLINE.md)          Linux's own drivers and ways
# Rules: a function is a task, named for what RobustBoot wants. It looks at what the kernel offers (a node, a file),
# never at its version: a newer Linux needs no change here, and neither kernel's way breaks the other's.
# Every function works on both, or says on stdout what is missing and returns 1.
# Test after any change here: tools/device/smoke.sh, on both.

# --- storage
# The phone's own disk is there: mainline starts init before it has found it (by 2 s). 10 s at most, so that a phone
# with a dead disk still gets its screen and adb. Prints the wait, in tenths of a second.
k_wait_disk() {   # disk (mmcblk0)
    _w=0; while [ $_w -lt 100 ] && [ ! -e /sys/class/block/${1}p1 ]; do /rb/bin/busybox usleep 100000; _w=$((_w + 1)); done
    # The first partition is there, the others may still be coming (7.4: 32 of 51 at this point, and no userdata for the
    # unlock). The kernel keeps the disk locked while it reads the table: opening it returns when all are there.
    /rb/bin/busybox dd if=/dev/$1 of=/dev/null bs=512 count=1 2>/dev/null
    echo $_w
}
# The SD card slot. Android's sdhci-msm adds only the boot disk's controller by itself and waits for this; Linux adds all
k_sd_slot() { [ ! -e /sys/kernel/sdhci_msm/add_host ] || echo 1 > /sys/kernel/sdhci_msm/add_host; }

# --- CPU
# The governor that rises at once: ondemand in Android's kernel; where there is none the kernel's own choice stays
# (schedutil in Linux)
# k_cpu_governor [governor]
k_cpu_governor() {
    _kg=${1:-ondemand}
    for _g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
        _kw=$_kg
        # leaving "performance" where there is no ondemand
        grep -qw $_kw ${_g%/*}/scaling_available_governors 2>/dev/null || { [ "$(cat $_g 2>/dev/null)" = performance ] && _kw=schedutil; }
        grep -qw $_kw ${_g%/*}/scaling_available_governors 2>/dev/null && echo $_kw 2>/dev/null > $_g
    done; return 0
}

# A core with nothing to do goes to deep sleep by itself: none has to be switched off for that. It counts that it has done
# so: Android's kernel lists the state too, but never uses it here (its command line forbids it)
k_cores_sleep() { [ "$(cat /sys/devices/system/cpu/cpu0/cpuidle/state1/usage 2>/dev/null || echo 0)" -gt 0 ]; }

# --- screen
# A kernel with a text console on the screen (Linux) writes its messages over the picture: they stay in dmesg only
k_console_off() {
    for _v in /sys/class/vtconsole/vtcon*; do
        case "$(cat $_v/name 2>/dev/null)" in *"frame buffer"*) echo 0 > $_v/bind ;; esac
    done; return 0
}

# --- battery
# Its directory in /sys: "battery" in Android's kernels, each driver's own name in Linux, found by its type
k_battery() {
    [ -d /sys/class/power_supply/battery ] && { echo /sys/class/power_supply/battery; return; }
    _b=$(grep -lx Battery /sys/class/power_supply/*/type 2>/dev/null | head -1)
    [ -n "$_b" ] && echo ${_b%/type}
}

# 1 when its current_now counts what goes into the battery as plus (as Linux documents it), -1 the other way round (Android's
# Qualcomm drivers). Its "Charging" is no help: it stays while a busy phone takes more than the cable gives.
k_battery_sign() { case $(k_battery) in */battery) echo -1 ;; *) echo 1 ;; esac; }

# --- Wi-Fi (Qualcomm WCNSS / pronto)
# The core started with the firmware in a folder laid out as Android's
k_wcnss_start() {   # firmware folder, log
    echo -n $1 > /sys/module/firmware_class/parameters/path
    if [ -e /dev/wcnss_wlan ]; then
        # Android: opening the node boots the core; the driver starts when fwpath is written
        ( exec 3<>/dev/wcnss_wlan; sleep 4 ) >/dev/null 2>>$2 &   # (its own stdout: the caller waits for ours to close)
        sleep 1
        echo sta > /sys/module/wlan/parameters/fwpath 2>>$2
        return 0
    fi
    # Linux: the core is a remoteproc, the driver (wcn36xx) follows it
    for _r in /sys/class/remoteproc/*; do
        case "$(cat $_r/firmware 2>/dev/null)" in wcnss*) ;; *) continue ;; esac
        [ "$(cat $_r/state)" = running ] || echo start > $_r/state 2>>$2 || { echo "the Wi-Fi core did not start"; return 1; }
        return 0
    done
    echo "this kernel has no driver for the Wi-Fi core"; return 1
}
# The interface's address. Android's driver finds it by itself: it is kept in a file. Linux's gets none from this
# bootloader (all zeros, and the interface does not start): it is given the kept one, so the router knows the phone
# again, or else a fixed one made from the serial number (02: = given locally, not by a maker).
k_wifi_address() {   # interface, file, log
    _a=$(cat /sys/class/net/$1/address 2>/dev/null)
    case $_a in
    00:00:00:00:00:00)
        _a=$(cat $2 2>/dev/null)
        [ -n "$_a" ] || _a=$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^androidboot.serialno=//p' | /rb/bin/busybox sha256sum |
                             sed -E 's/^(..)(..)(..)(..)(..).*/02:\1:\2:\3:\4:\5/')
        /rb/bin/busybox ifconfig $1 hw ether $_a 2>>$3 || { echo "cannot give $1 an address"; return 1; } ;;
    ??:??:??:??:??:??) [ "$(cat $2 2>/dev/null)" = "$_a" ] || echo "$_a" > $2 ;;
    esac
}

# --- /data's encryption
# Whether this kernel can ask the phone's TrustZone for the key (what the unlock module needs)
k_unlock_ready() {
    [ -e /dev/qseecom ] || { echo "this kernel ($(uname -r | cut -d- -f1)) has no way to the phone's TrustZone: /data stays locked"; return 1; }
}
# How /data may be opened, from the command line of the image: rb.unlock=
#   rw (or nothing)   as Android does
#   ro                look only: for a kernel whose writing to the real /data is not proven
#   manual            not by itself at start, and then look only (tests)
k_unlock_mode() {
    _m=$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^rb\.unlock=//p' | tail -1); echo ${_m:-rw}
}

# --- Mounting a card or a drive: what RobustBoot opens, and how
K_CARD_FS="vfat exfat ext4 f2fs ntfs"
k_card_fs() { case " $K_CARD_FS " in *" $1 "*) return 0 ;; esac; return 1; }
# FAT keeps long names as Unicode; the kernels' default shows them in Latin-1, any other script as "????" (such a file
# cannot even be opened). exFAT, ext4 and f2fs are UTF-8 by themselves. NTFS: mainline's ntfs3 writes (a drive Windows
# did not close cleanly only opens to read); 4.19's old driver can hardly write, so it only reads.
# FAT and exFAT have no owners. Where an add-on gets a folder as it is (before Linux 5.12, core/rb-addon), all may write there
k_open_card() { case $(uname -r) in [1-4].*|5.[0-9].*|5.1[01].*) echo ,umask=0 ;; esac; }
# k_mount <type> <device> <folder>
k_mount() {
    case $1 in
    vfat|msdos) mount -t vfat -o utf8$(k_open_card) "$2" "$3" ;;
    exfat) _o=$(k_open_card); mount -t exfat ${_o:+-o ${_o#,}} "$2" "$3" ;;
    ntfs) mount -t ntfs3 -o iocharset=utf8 "$2" "$3" 2>/dev/null || mount -t ntfs3 -o ro,iocharset=utf8 "$2" "$3" 2>/dev/null || mount -t ntfs -o ro,nls=utf8 "$2" "$3" ;;
    *) mount -t "$1" "$2" "$3" ;;
    esac
}
