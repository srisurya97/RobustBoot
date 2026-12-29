# RobustBoot architecture

RobustBoot is a small Linux system of its own: the phone's kernel (rebuilt from its source), busybox, and the
RobustUI screens, without an Android userspace.

## Layers
```
┌──────────────────────────────────────────────────────────────────────────────────┐
│ RobustUI (core/rb-ui): LVGL screens on the framebuffer, touch/keys/USB HID input │
│ Operations (core/scripts/rb-do.sh,.d/): backup, restore, flash, format, install,   │
│   multi-boot items, Wi-Fi; one at a time, the write guard is enforced here        │
├──────────────────────────────────────────────────────────────────────────────────┤
│ Base (core/init, core/rb-*): busybox init, devtmpfs + uevent helper (partition    │
│   links), rb-props (Android property area for zip installers), rb-lp (super       │
│   partitions), rb-reboot, static adbd on a configfs USB gadget                    │
│ rb-tools (tools/rb-tools): static upstream tools (busybox, e2fsprogs, f2fs-tools, │
│   kexec, sgdisk, wpa_supplicant...) per CPU target                                │
├──────────────────────────────────────────────────────────────────────────────────┤
│ Kernel, one per family: Linux 7.4 (families/.../kernel-mainline), or Android's    │
│   4.19 with RobustBoot's options (tools/kernel, families/.../kernel)              │
└──────────────────────────────────────────────────────────────────────────────────┘
   assembled by tools/host/make-image.sh into a boot image (header v0)
```

Everything a phone needs to know comes from its profile (docs/PORTING.md): generic code names no device.

## Why a system of its own
- The screens, adb and scripts share the same operations, with one write guard.
- It builds in minutes, and its screens can be seen on a computer (`tools/ui/preview.sh`).
- It is small: some 24 MiB unpacked, well inside the bootloader's ramdisk limit.
- Everything in it can be published: what is a maker's own is used from the phone, never shipped.

So it brings what Android's userspace would: init and device nodes (busybox init, devtmpfs), properties for zip installers
(rb-props), adbd (static build), super partitions (rb-lp), encrypted /data (docs/design/UNLOCK.md), fastbootd (rb-fastbootd).

## UI choice: LVGL
| Option | Verdict |
|---|---|
| **LVGL** (C, MIT) | **chosen**: made for embedded touch screens, fbdev and evdev drivers, static musl build, ~1.4 MB |
| AOSP minui text menu | too limited (volume keys only) |
| Qt / Flutter | too big for a recovery ramdisk, slow to build |

Display and input are profile facts (`DISPLAY_*`, `INPUT_*`); the resolution is read from the framebuffer.
`core/rb-ui/src/ui.c` includes the screens from `screens/NN-*.c` in order: one compile unit, so screens share helpers.

## Write guard
Which partitions may be written is decided by a list, not by guessing from the phone. `core/scripts/rb-part-class.sh` classes every partition of the phone's own disk from the device's
`partitions.conf` and RobustBoot's built-in Qualcomm rules (`core/scripts/qcom-partitions.conf`, which also cover
each name's `bak`, `_a`, `_b` copies); first match wins:

| Class | Comes from | Written |
|---|---|---|
| protected | boot chain, TrustZone, secure config | never |
| identity | IMEI/EFS, calibration, device info, `/data`'s key (oem) | only by a restore of the phone's own backup; a factory reset deletes the old key folder; before another Android starts, two label notes are taken off `persist` (`rb-labels.sh`) |
| other | the lists' `writable` and `keep` names, partitions RobustBoot made | yes |
| unknown | named by neither file | never (shown as protected) |

Partition type IDs are not used: Xiaomi marks `sbl1` as SBL1 but its copy `sbl1bak` as "basic data".

Two layers enforce it. rb-do's `guard` refuses a command on a protected, identity or unknown partition. Below it,
`rb-part-class.sh --apply` sets those partitions read-only in the kernel (`blockdev --setro`), so zip installers,
the terminal and `adb shell dd` are refused too: at start before adb (rb-init.sh), after /cache is mounted
(rb-ui-start.sh), for each new partition (rb-hotplug.sh), and when every rb-do operation ends. rb-do lifts it only
for an identity partition it restores, for the factory reset's key folder, and rb-labels.sh for `persist`. Whole disks stay writable for
rb-do's own table changes (which keep protected partitions in place).

A phone whose profile is `unverified` gets ordinary writes to known partitions (flash, install, format, restore,
wipe) but no partition table changes, no systems and no RobustBoot in boot. A RobustBoot on a phone it was not built
for (device tree mismatch) writes nothing. The home screen shows "Unknown partitions: left alone" when the phone has
partitions nobody named, or lacks ones the profile names (`rb-part-class.sh --missing`).

## The image
`tools/host/make-image.sh` builds the whole image from scratch: a boot image (header v0) with the family's kernel and a ramdisk of
RobustBoot's own files only.

| Called with | Makes |
|---|---|
| `<vendor/family> <kernel> <rb-ui> <model dir> <out.img>` | one image for every phone of the family; this is what is released |
| `<vendor/codename> <kernel> <rb-ui> <model.txt> <out.img>` | an image for one phone |

`<kernel>` is a file or a name, `mainline` or `4.19`; `<model dir>` is what `tools/ui/preview.sh` made. `tools/host/build.sh` does all of it in one go. The
same image goes into recovery or into boot (RobustBoot first at power-up, with the boot menu); it finds out which at run time
(`rb.slot=boot` on boot's copy).

| In the ramdisk | From |
|---|---|
| `/init` → busybox; `/system/etc/inittab` | `core/init/inittab` |
| `/rb/init/rb-init.sh`, `rb-hotplug.sh`, `rb-adbd.sh` | `core/init/`: system start, partition links, USB gadget + adbd |
| `/rb/bin/*` | the rb-tools bundle (busybox, kexec, e2fsprogs, f2fs-tools...), adbd, and the C tools of `core/rb-*` (built in Docker by make-image.sh) |
| `/system/bin/*` | busybox applet links, `getprop`/`setprop` (rb-props), `reboot`; the scripts from `core/scripts/` (rb-do, rb-model, rb-wifi, rb-kexec-boot, rb-ui-start) and `rb-ui` |
| `/rb/devices/<codename>/` | each device's profile: `device.env` (family + device merged), `partitions.conf`, `model.txt` (splash), `prop.default` (product names zip installers check), its own `wifi/` and `rootfs/` |
| `/rb/wifi/`, `/system/etc/recovery.fstab` etc. | the family's Wi-Fi config and `rootfs/` |
| `/rb/label.txt`, `/rb/own-cmdline.txt` | version label, own command line |

At start rb-init.sh reads the phone's device tree (`/proc/device-tree/compatible`) and copies the profile whose
`DEVICE_DT_COMPATIBLE` it lists to `/rb/device.env`, `/rb/partitions.conf`, `/rb/model.txt`, `/rb/prop.default`
(and its wifi/ and rootfs/ over them); `/rb/device-id` says which. No match: the first profile, and rb-do refuses
partition writes. A family image needs the same boot header values and CPU in every member (make-image.sh checks)
and fits the strictest `RAMDISK_END_MAX` of them; it is ~4 KiB bigger than a device image per extra device.
