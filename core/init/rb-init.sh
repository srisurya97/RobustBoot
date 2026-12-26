#!/rb/bin/busybox sh
# RobustBoot's system start (busybox init, sysinit): everything the TWRP base used to set up, as small as possible.
B=/rb/bin/busybox
export PATH=/rb/bin:/system/bin
. /system/bin/rb-kernel.sh   # k_...: what differs between kernels
$B mount -t proc proc /proc
$B mount -t sysfs sysfs /sys
$B mount -t devtmpfs devtmpfs /dev
$B ln -s /dev/mapper/control /dev/device-mapper   # Android's name for it: a ROM's installer opens this one (libdm)
$B mkdir -p /dev/pts /dev/block/by-name /dev/block/mapper /dev/block/bootdevice /dev/graphics /dev/usb-ffs/adb
$B mount -t devpts devpts /dev/pts
$B mount -t tmpfs -o mode=0755 tmpfs /tmp
$B mount -t tmpfs -o mode=0755 tmpfs /mnt
$B mount -t configfs configfs /config 2>/dev/null
$B mount -t pstore pstore /sys/fs/pstore 2>/dev/null
$B mount -t debugfs debugfs /sys/kernel/debug 2>/dev/null
# Under the internal storage's mount (rb-do.sh sdcard_follow): while /data is closed, a push there fails instead of
# landing in memory
[ -d /sdcard ] && $B mount -t tmpfs -o ro,mode=0755 tmpfs /sdcard
echo "[$($B cut -d' ' -f1 /proc/uptime)] RobustBoot init" > /tmp/rb-init.log
exec >> /tmp/rb-init.log 2>&1
# Android paths the scripts, the device's fstab and zip installers use
$B ln -sf /dev/fb0 /dev/graphics/fb0
$B ln -sf ../by-name /dev/block/bootdevice/by-name
bd=$($B tr ' ' '\n' < /proc/cmdline | $B sed -n 's/^androidboot.bootdevice=//p')
[ -n "$bd" ] && { $B mkdir -p /dev/block/platform/$bd /dev/block/platform/soc/$bd
                  $B ln -sf /dev/block/by-name /dev/block/platform/$bd/by-name
                  $B ln -sf /dev/block/by-name /dev/block/platform/soc/$bd/by-name; }
T() { echo "[$($B cut -d' ' -f1 /proc/uptime)] $*"; }
T "mounts done"
# The loopback interface, up as Android's init brings it up (ifup lo): without it nothing on the phone reaches
# 127.0.0.1, so wireless adb could not be reached through adb forward, and local tools that talk over it fail
$B ip link set lo up
# Which phone this is: the image carries a profile per device (/rb/devices/<codename>/, tools/host/make-image.sh; one
# for a device image, every member's for a family image). The one whose DEVICE_DT_COMPATIBLE the device tree lists is
# copied over /rb (device.env, partitions.conf, model.txt, prop.default, wifi/) and its rootfs/ over /. No match:
# the family's general profile (DEVICE_FALLBACK=yes; DEVICE_DT_COMPATIBLE there lists the chips), its codename from
# the device tree (installers compare it), its shown name the family's; else the first profile, and rb-do refuses partition writes (its device tree check), so the UI still starts.
dtc=$($B tr '\000' '\n' < /proc/device-tree/compatible 2>/dev/null)
pick=""; general=""
for d in /rb/devices/*; do
    c=$($B sed -n 's/^DEVICE_DT_COMPATIBLE=//p' $d/device.env | $B tr -d '"' | $B tr ' ' '\n')
    [ -n "$c" ] && echo "$dtc" | $B grep -qxF "$c" || continue
    if $B grep -q '^DEVICE_FALLBACK=yes' $d/device.env; then general=$d; else pick=$d; break; fi
done
[ -n "$pick" ] || pick=$general
[ -n "$pick" ] || { for d in /rb/devices/*; do pick=$d; break; done
                    T "no profile matches this phone ($(echo $dtc)): using ${pick##*/}, partition writes refused"; }
for f in device.env partitions.conf model.txt prop.default; do $B cp $pick/$f /rb/$f; done
if [ "$pick" = "$general" ]; then   # the name its maker gave it: the last one, "vendor,name"
    n=$(echo "$dtc" | $B tail -1); n=$(echo "${n##*,}" | $B tr -cd 'a-z0-9_-')
    [ -z "$n" ] || $B sed -i -E "/^(DEVICE_CODENAME=|codename=|ro\.[a-z._]*(device|build\.product|product\.name)=)/ s/${pick##*/}/$n/g" /rb/device.env /rb/model.txt /rb/prop.default
fi
[ -d $pick/wifi ] && $B cp $pick/wifi/* /rb/wifi/
[ -d $pick/rootfs ] && $B cp -a $pick/rootfs/. /
echo ${pick##*/} > /rb/device-id
T "profile: ${pick##*/}"
# Block device links: for what exists now (coldplug), then the kernel calls the helper for every change
$B sed -n 's/^DISK=//p' /rb/device.env | $B sed 's#.*/##' > /rb/disk
# Android kernels set CONFIG_STATIC_USERMODEHELPER with an empty path: the kernel starts no helper program, so
# /proc/sys/kernel/hotplug is ignored. Device events come over netlink instead (busybox uevent, like Android's
# ueventd); it is started before the coldplug, so nothing in between is missed.
$B uevent /rb/init/rb-hotplug.sh </dev/null >/dev/null 2>&1 &
# The links, the write guard and super below need the disk's partitions
w=$(k_wait_disk $($B cat /rb/disk))
[ $w = 0 ] || T "waited for the disk: $((w / 10)).$((w % 10)) s"
for u in /sys/class/block/*/uevent; do
    ( . "$u" 2>/dev/null; RB_COLDPLUG=1 ACTION=add SUBSYSTEM=block DEVNAME=$DEVNAME PARTNAME=$PARTNAME $B sh /rb/init/rb-hotplug.sh )
done
echo /rb/init/rb-hotplug.sh > /proc/sys/kernel/hotplug 2>/dev/null   # kernels that do allow helpers
k_sd_slot
T "coldplug done: $($B ls /dev/block/by-name | $B wc -l) partition links"
# The write guard in the kernel, before adb starts: protected, identity and unknown partitions read-only
# (rb-part-class.sh; partitions RobustBoot made are writable again once /cache is mounted, rb-ui-start.sh)
T "$($B sh /system/bin/rb-part-class.sh --apply)"
# Properties (rb-props: bionic's area, for zip installers): the image's own, then the bootloader's androidboot.*
{ $B tr ' ' '\n' < /proc/cmdline | $B sed -n 's/^androidboot\.\([^=]*\)=\(.*\)/ro.boot.\1=\2/p'
  s=$($B tr ' ' '\n' < /proc/cmdline | $B sed -n 's/^androidboot.serialno=//p'); [ -n "$s" ] && echo "ro.serialno=$s"
  echo "ro.bootmode=recovery"
} > /tmp/rb-props.boot
/rb/bin/rb-props init /rb/prop.default /tmp/rb-props.boot && echo "properties: $(/rb/bin/rb-props list | $B wc -l)"
T "properties done"
# The logical partitions inside super (as Android's first stage maps them): /dev/block/mapper/<name>, read-only
sm=$($B sed -n 's/^SUPER_METADATA_PART=//p' /rb/device.env)
[ -n "$sm" ] && [ -e /dev/block/by-name/$sm ] && /rb/bin/rb-lp map /dev/block/by-name/$sm
T "super mapped"
# Every CPU core online (the bootloader leaves some off), a governor that rises at once
for c in /sys/devices/system/cpu/cpu[0-9]*; do echo 1 2>/dev/null > $c/online; done
k_cpu_governor
echo "[$($B cut -d' ' -f1 /proc/uptime)] init done"
