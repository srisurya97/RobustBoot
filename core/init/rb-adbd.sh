#!/rb/bin/busybox sh
# The USB gadget (configfs) with adb on FunctionFS, and adbd. busybox init starts this again whenever adbd ends.
export PATH=/system/bin:/rb/bin
B=/rb/bin/busybox
G=/config/usb_gadget/g1   # the names Android and TWRP use (g1, b.1): some vendor kernels look for them
# a property, or the default when it is missing or empty (configfs strings must never be left empty)
p() { v=$(/rb/bin/rb-props get "$1" "" 2>/dev/null); [ -n "$v" ] && echo "$v" || echo "$2"; }
if [ ! -d $G ]; then
    $B mkdir -p $G/strings/0x409 $G/configs/b.1/strings/0x409 $G/functions/ffs.adb
    # Linux shows a USB device by the name usb.ids has for its number, not by the strings below: the profile names one of the
    # maker's (USB_ID=vendor:product, hexadecimal). Without: Google's "charging + debug". Every adb and fastboot finds it
    # by its interfaces, Windows by the descriptors below.
    id=$($B sed -n 's/^USB_ID=//p' /rb/device.env 2>/dev/null | $B tr -d '" '); case $id in ????:????) ;; *) id=18d1:4ee7 ;; esac
    echo 0x${id%:*} > $G/idVendor; echo 0x${id#*:} > $G/idProduct; echo 0x0200 > $G/bcdUSB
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
# the names adb shows for the phone (adb devices -l): adbd reads them from here (patch 0100)
export ADBD_PRODUCT_NAME="$(p ro.product.name RobustBoot)" ADBD_PRODUCT_MODEL="$(p ro.product.model RobustBoot)" \
       ADBD_PRODUCT_DEVICE="$(p ro.product.device RobustBoot)"
# At the phone's start the remembered port is in /cache, which rb-ui-start.sh mounts at the same time: adbd waits for it (a
# second; four at most, so that adb comes whatever happens there). Started without it, it had to be killed and started again,
# and a computer that saw the phone twice within three seconds sometimes lost it.
i=0; while [ ! -e /tmp/rb-adb-go ] && [ $i -lt 40 ] && [ "$($B cut -d. -f1 /proc/uptime)" -lt 20 ]; do $B sleep 0.1; i=$((i + 1)); done
# wireless adb: the port RobustUI's ADB screen sets (setprop service.adb.tcp.port, then ctl.restart adbd); 0 = off
export ADBD_TCP_PORT="$(p service.adb.tcp.port 0)"
/rb/bin/adbd >> /tmp/rb-adbd.log 2>&1 &
pid=$!
# adbd writes its descriptors into ep0; the endpoints appear; then the gadget is attached to the USB controller
i=0; while [ ! -e /dev/usb-ffs/adb/ep1 ] && [ $i -lt 50 ]; do $B sleep 0.1; i=$((i + 1)); done
# Attach the gadget to the USB controller. On santoni the first try right after adbd's start fails with "No such
# device" (found 2026-12-19: the controller was ready, a second try a moment later worked); so: try until it holds.
n=0
while [ -z "$(cat $G/UDC 2>/dev/null)" ] && [ $n -lt 30 ]; do
    u=$($B ls /sys/class/udc 2>/dev/null | $B head -1)
    [ -n "$u" ] && echo "$u" > $G/UDC 2>>/tmp/rb-adbd.log
    [ -n "$(cat $G/UDC 2>/dev/null)" ] && break
    n=$((n + 1)); $B sleep 0.5
done
echo "[$($B cut -d' ' -f1 /proc/uptime)] gadget on '$(cat $G/UDC)' after $n retries (ep1 after $i)" >> /tmp/rb-adbd.log
# When the cable goes out, adbd may close ep0 and open it again; the kernel then takes the gadget off the controller, and
# no computer sees the phone any more when the cable is back (found on santoni 2026-12-23, "connected" stayed on the
# screen). Android's init attaches it again (sys.usb.ffs.ready); here this loop does, once the endpoints are back.
held=0
while kill -0 $pid 2>/dev/null; do
    c=""; read -r c < $G/UDC 2>/dev/null
    # a hold left by a change that was cut short must not leave the phone without USB: 15 s at most
    if [ -e /tmp/rb-usb-hold ]; then held=$((held + 1)); [ $held -gt 15 ] && rm -f /tmp/rb-usb-hold; else held=0; fi
    # (rb-do.sh usb-drive changes the gadget: hands off while it does)
    if [ -z "$c" ] && [ ! -e /tmp/rb-usb-hold ] && [ -e /dev/usb-ffs/adb/ep1 ]; then
        u=$($B ls /sys/class/udc 2>/dev/null | $B head -1)
        [ -n "$u" ] && echo "$u" 2>/dev/null > $G/UDC &&
            echo "[$($B cut -d' ' -f1 /proc/uptime)] gadget attached again" >> /tmp/rb-adbd.log
    fi
    $B sleep 1
done
wait $pid
echo "adbd ended ($?)" >> /tmp/rb-adbd.log
echo "" > $G/UDC 2>/dev/null
$B sleep 1
