# The RobustBoot image

`tools/host/make-image.sh <vendor/codename> <Image.gz-dtb> <rb-ui> <model.txt> <out.img>` builds the whole image from
scratch: a boot image (header v0) with the family's kernel and a ramdisk made of RobustBoot's own files only. The
same image goes into recovery (RobustBoot as the recovery) or into boot (RobustBoot first at power-up, with the boot
menu); it finds out which at run time (`rb.slot=boot` on boot's copy).

| In the ramdisk | From |
|---|---|
| `/init` → busybox; `/system/etc/inittab` | `core/init/inittab` |
| `/rb/init/rb-init.sh`, `rb-hotplug.sh`, `rb-adbd.sh` | `core/init/`: system start, partition links, USB gadget + adbd |
| `/rb/bin/*` | the rb-tools bundle (busybox, kexec, e2fsprogs, f2fs-tools...), adbd, and the C tools `rb-lp`, `rb-props`, `rb-reboot` (built in Docker by make-image.sh) |
| `/system/bin/*` | busybox applet links, `getprop`/`setprop` (rb-props), `reboot`; the scripts from `core/scripts/` (rb-do, rb-model, rb-wifi, rb-launch, rb-kexec-boot, rb-ui-start from its `.in` template) and `rb-ui` |
| `/rb/device.env`, `/rb/partitions.conf`, `/rb/wifi/` | the merged profile (family + device), its partition policy, Wi-Fi config |
| `/system/etc/recovery.fstab` etc. | `rootfs/` of the family, then of the device |
| `/rb/prop.default` | generated: product names and build properties zip installers check |
| `/rb/model.txt`, `/rb/label.txt`, `/rb/own-cmdline.txt` | the fallback model, version label, own command line |

make-image.sh refuses an image whose ramdisk would end past the device's `RAMDISK_END_MAX`.

## How it starts
docs/BOOT-FLOW.md, step by step.

## Testing an image
`fastboot boot <out.img>` first when it is risky (RAM only); then write it to recovery with a read-back check.
`RB_TEST_DEADMAN=<s>` builds a test image that restarts by itself unless kept over adb (unattended tests; test
builds only).
