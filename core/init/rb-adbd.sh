#!/rb/bin/busybox sh
# The USB gadget (configfs) with adb on FunctionFS, and adbd. busybox init starts this again whenever adbd ends.
export PATH=/system/bin:/rb/bin
B=/rb/bin/busybox
G=/config/usb_gadget/g1   # the names Android and TWRP use (g1, b.1): some vendor kernels look for them
p() { /rb/bin/rb-props get "$1" "$2"; }
if [ ! -d $G ]; then
    $B mkdir -p $G/strings/0x409 $G/configs/b.1/strings/0x409 $G/functions/ffs.adb
    echo 0x18d1 > $G/idVendor; echo 0xd001 > $G/idProduct; echo 0x0200 > $G/bcdUSB
    p ro.serialno RobustBoot > $G/strings/0x409/serialnumber
    p ro.product.manufacturer RobustBoot > $G/strings/0x409/manufacturer
    p ro.product.model RobustBoot > $G/strings/0x409/product
    echo adb > $G/configs/b.1/strings/0x409/configuration
    echo 500 > $G/configs/b.1/MaxPower
    $B ln -s $G/functions/ffs.adb $G/configs/b.1/f1
    # Microsoft OS descriptors, as Android sets them (Windows finds the adb driver without an .inf)
    [ -d $G/os_desc ] && { echo 1 > $G/os_desc/use; echo 0x1 > $G/os_desc/b_vendor_code; echo MSFT100 > $G/os_desc/qw_sign
                           $B ln -s $G/configs/b.1 $G/os_desc/b.1; }
fi
grep -q " /dev/usb-ffs/adb " /proc/mounts || $B mount -t functionfs adb /dev/usb-ffs/adb
/rb/bin/adbd >> /tmp/rb-adbd.log 2>&1 &
pid=$!
# adbd writes its descriptors into ep0; the endpoints appear; then the gadget is attached to the USB controller
i=0; while [ ! -e /dev/usb-ffs/adb/ep1 ] && [ $i -lt 50 ]; do $B sleep 0.1; i=$((i + 1)); done
[ -n "$(cat $G/UDC 2>/dev/null)" ] || $B ls /sys/class/udc | $B head -1 > $G/UDC
echo "[$($B cut -d' ' -f1 /proc/uptime)] gadget on $(cat $G/UDC), ep1 after $i tries" >> /tmp/rb-adbd.log
wait $pid
echo "adbd ended ($?)" >> /tmp/rb-adbd.log
echo "" > $G/UDC 2>/dev/null
$B sleep 1
