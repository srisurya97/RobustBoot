#!/bin/bash
# collect-facts.sh: read-only facts about a phone, for writing (or checking) its RobustBoot device profile.
# Run on a computer with the phone on adb (Android, LineageOS, TWRP or RobustBoot; root helps but is not needed):
#     tools/device/collect-facts.sh > facts-<codename>.txt
# It only reads. Nothing is written to the phone. Serial numbers, IMEIs, MAC addresses and Wi-Fi names are left out
# or masked, so the result can be shared in an issue or a chat. Look it over before you share it anyway.
set -u
A=(adb ${ANDROID_SERIAL:+-s "$ANDROID_SERIAL"})
"${A[@]}" get-state >/dev/null 2>&1 || { echo "no phone on adb" >&2; exit 1; }
sh(){ "${A[@]}" shell "$@" 2>/dev/null | tr -d '\r'; }
# root when available (su on Android; recoveries are root already)
if [ "$(sh id -u)" = 0 ]; then R(){ sh "$*"; }
elif sh "su -c id -u" | grep -qx 0; then R(){ sh "su -c '$*'"; }
else R(){ sh "$*"; }; echo "# (not root: some sections stay empty)"; fi
mask(){ sed -E 's/([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}/XX:XX:XX:XX:XX:XX/g; s/\b[0-9]{14,16}\b/<number>/g;
                 s/(serial(no)?[^=:]*[=:] *)[^ ]+/\1<serial>/Ig; s/(androidboot\.serialno=)[^ ]+/\1<serial>/g'; }
sec(){ echo; echo "== $*"; }

sec "product (getprop)"
sh getprop | grep -E '\[ro\.(product|build\.product|build\.fingerprint|build\.version\.release|hardware|board|boot\.hardware|bootloader|boot\.bootdevice|boot\.mode|boot\.slot_suffix|boot\.dynamic_partitions|build\.ab_update|treble\.enabled)' | mask
sec "device tree (DEVICE_DT_COMPATIBLE, model)"
R 'cat /proc/device-tree/compatible' | tr '\0' '\n'; echo "model: $(R 'cat /proc/device-tree/model' | tr -d '\0')"
R 'cat /proc/device-tree/qcom,board-id 2>/dev/null' | od -An -tx4 | sed 's/^/board-id:/'
R 'cat /proc/device-tree/qcom,msm-id 2>/dev/null' | od -An -tx4 | sed 's/^/msm-id:/'
sec "kernel and command line (BOOT_CMDLINE)"
R 'cat /proc/version'; R 'cat /proc/cmdline' | mask
sec "CPU"
R 'cat /proc/cpuinfo' | grep -iE 'hardware|processor|implementer|part' | sort | uniq -c | head
sec "disks (DISK, SECTOR_SIZE)"
R 'cat /proc/partitions'
for d in $(R 'ls /sys/block' | grep -E '^(mmcblk[0-9]+|sd[a-z])$'); do
  echo "$d: logical $(R "cat /sys/block/$d/queue/logical_block_size") B, size $(R "cat /sys/block/$d/size") sectors"; done
sec "partitions by name (partitions.conf)"
for b in /dev/block/by-name /dev/block/bootdevice/by-name; do o=$(R "ls -l $b" | awk '{print $(NF-2), $NF}'); [ -n "$o" ] && { echo "$b:"; echo "$o"; break; }; done
sec "partition sizes"
for p in $(R 'ls /dev/block/by-name /dev/block/bootdevice/by-name' | sort -u); do
  n=$(R "readlink -f /dev/block/by-name/$p || readlink -f /dev/block/bootdevice/by-name/$p" | head -1); n=${n##*/}
  [ -n "$n" ] && echo "$p $n $(( $(R "cat /sys/class/block/$n/size") / 2 )) KiB"; done
sec "dynamic partitions (SUPER_METADATA_PART)"
R 'ls /dev/block/mapper' ; R 'dmctl list devices 2>/dev/null'
sec "boot image header of boot and recovery (BOOT_*)"
for p in boot recovery; do
  echo "$p: $(R "dd if=/dev/block/by-name/$p bs=2048 count=1 2>/dev/null || dd if=/dev/block/bootdevice/by-name/$p bs=2048 count=1 2>/dev/null" | od -An -tx4 -N48 | tr -s ' ')"; done
echo "(words: magic magic kernel_size kernel_addr ramdisk_size ramdisk_addr second_size second_addr tags_addr page_size header_version os_version)"
sec "input devices (INPUT_TOUCH_NAME, INPUT_KEYS_NAMES)"
R 'cat /proc/bus/input/devices' | grep -E '^(N|H|B: (PROP|EV|ABS))'
sec "display (DISPLAY_*)"
R 'cat /sys/class/graphics/fb0/name /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel /sys/class/graphics/fb0/stride' 2>/dev/null
for l in $(R 'ls /sys/class/leds'); do echo "led $l: $(R "cat /sys/class/leds/$l/max_brightness") max, now $(R "cat /sys/class/leds/$l/brightness")"; done
R 'cat /sys/class/graphics/fb0/msm_fb_panel_info 2>/dev/null' | head -5
R 'cat /sys/class/graphics/fb0/msm_fb_type 2>/dev/null'
sec "Wi-Fi (WIFI_*)"
R 'ls /sys/class/net'; R 'ls -l /sys/class/net/wlan0/device/driver 2>/dev/null' | awk '{print $NF}'
R 'ls /dev/wcnss_wlan /sys/module/wlan /sys/module/pronto_wlan 2>&1' | head
sec "USB gadget"
R 'ls /sys/class/udc /config/usb_gadget 2>/dev/null'
sec "fstab (rootfs/system/etc/recovery.fstab)"
for f in /system/etc/recovery.fstab /etc/recovery.fstab /vendor/etc/fstab.qcom $(R 'ls /vendor/etc/fstab.* 2>/dev/null'); do
  c=$(R "cat $f 2>/dev/null"); [ -n "$c" ] && { echo "-- $f"; echo "$c" | grep -v '^#'; }; done
sec "mounts"
R 'cat /proc/mounts' | grep -E '^/dev/(block|root)'
sec "bootloader (ask the tester): does 'fastboot boot <image>' work? does the phone start an image whose ramdisk is big?"
