# The RobustBoot image

`tools/host/make-image.sh <vendor/codename> <Image.gz-dtb> <rb-ui> <model.txt> <out.img>` builds the whole image from
scratch for one device; `tools/host/make-image.sh <vendor/family> <Image.gz-dtb> <rb-ui> <model dir> <out.img>` builds
one image for every device of a family (e.g. `xiaomi/mi8937`: santoni and ugg; `<model dir>` is tools/ui/preview.sh's
output, `<model dir>/<vendor>/<codename>/model-phone.txt` per device). Either way it is a boot image (header v0) with the family's kernel and a ramdisk made of RobustBoot's own files only. The
same image goes into recovery (RobustBoot as the recovery) or into boot (RobustBoot first at power-up, with the boot
menu); it finds out which at run time (`rb.slot=boot` on boot's copy).

| In the ramdisk | From |
|---|---|
| `/init` → busybox; `/system/etc/inittab` | `core/init/inittab` |
| `/rb/init/rb-init.sh`, `rb-hotplug.sh`, `rb-adbd.sh` | `core/init/`: system start, partition links, USB gadget + adbd |
| `/rb/bin/*` | the rb-tools bundle (busybox, kexec, e2fsprogs, f2fs-tools...), adbd, and the C tools `rb-lp`, `rb-props`, `rb-reboot` (built in Docker by make-image.sh) |
| `/system/bin/*` | busybox applet links, `getprop`/`setprop` (rb-props), `reboot`; the scripts from `core/scripts/` (rb-do, rb-model, rb-wifi, rb-launch, rb-kexec-boot, rb-ui-start) and `rb-ui` |
| `/rb/devices/<codename>/` | each device's profile: `device.env` (family + device merged), `partitions.conf`, `model.txt` (splash), `prop.default` (product names zip installers check), its own `wifi/` and `rootfs/` |
| `/rb/wifi/`, `/system/etc/recovery.fstab` etc. | the family's Wi-Fi config and `rootfs/` |
| `/rb/label.txt`, `/rb/own-cmdline.txt` | version label, own command line |

At start rb-init.sh reads the phone's device tree (`/proc/device-tree/compatible`) and copies the profile whose
`DEVICE_DT_COMPATIBLE` it lists to `/rb/device.env`, `/rb/partitions.conf`, `/rb/model.txt`, `/rb/prop.default`
(and its wifi/ and rootfs/ over them); `/rb/device-id` says which. No match: the first profile, and rb-do refuses
partition writes. A family image needs the same boot header values and CPU in every member (make-image.sh checks)
and fits the strictest `RAMDISK_END_MAX` of them; it is ~4 KiB bigger than a device image per extra device.

## How it starts
docs/BOOT-FLOW.md, step by step.

## Testing an image
`fastboot boot <out.img>` first when it is risky (RAM only); then write it to recovery with a read-back check.
