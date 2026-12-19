# RobustBoot architecture

RobustBoot is a small Linux system of its own: the phone's kernel (rebuilt from its source), busybox, and the
RobustUI screens. Since 0.3.0 it uses no TWRP and no Android userspace. Until 0.2.1 it ran on a TWRP base;
docs/TWRP-PARITY.md and docs/TESTS.md keep that history.

## Layers
```
┌──────────────────────────────────────────────────────────────────────────────────┐
│ RobustUI (core/rb-ui): LVGL screens on the framebuffer, touch/keys/USB HID input │
│ Operations (core/scripts/rb-do.sh): backup, restore, flash, format, install,      │
│   multi-boot items, Wi-Fi; one at a time, the write guard is enforced here        │
├──────────────────────────────────────────────────────────────────────────────────┤
│ Base (core/init, core/rb-*): busybox init, devtmpfs + uevent helper (partition    │
│   links), rb-props (Android property area for zip installers), rb-lp (super       │
│   partitions), rb-reboot, static adbd on a configfs USB gadget                    │
│ rb-tools (tools/rb-tools): static upstream tools (busybox, e2fsprogs, f2fs-tools, │
│   kexec, sgdisk, wpa_supplicant...) per CPU target                                │
├──────────────────────────────────────────────────────────────────────────────────┤
│ Kernel (tools/kernel): one per family, from the ROM's own source, plus RobustBoot │
│   options (core/kernel, families/.../kernel)                                      │
└──────────────────────────────────────────────────────────────────────────────────┘
   assembled by tools/host/make-image.sh into a boot image (header v0): seconds
```

Everything a phone needs to know comes from its profile (docs/PORTING.md): generic code names no device.

## Why no TWRP
- TWRP's GUI is fused with its backend in one `recovery` binary; RobustBoot needs operations that the UI, adb and
  scripts share, with one write guard.
- A TWRP build is an Android build (1 h 40 min per change). RobustBoot builds in minutes and its screens can be
  previewed on a computer (`tools/ui/preview.sh`).
- The TWRP base was 86 MiB unpacked and close to the bootloader's ramdisk limit; RobustBoot's own is 24 MiB.
- Its proprietary parts (Keymaster, qseecomd...) could not be shipped in a public project anyway.

What TWRP gave and RobustBoot now does itself: init and device nodes (busybox init, devtmpfs), properties for zip
installers (rb-props), adbd (static build), super partitions (rb-lp). Still open: unlocking encrypted /data
(docs/UNLOCK.md), fastbootd.

## UI choice: LVGL
| Option | Verdict |
|---|---|
| **LVGL** (C, MIT) | **chosen**: made for embedded touch screens, fbdev and evdev drivers, static musl build, ~1.4 MB |
| TWRP GUI | rejected (above) |
| AOSP minui text menu | too limited (volume keys only) |
| Qt / Flutter | too big for a recovery ramdisk, slow to build |

Display and input are profile facts (`DISPLAY_*`, `INPUT_*`); the resolution is read from the framebuffer.
`core/rb-ui/src/ui.c` includes the screens from `screens/NN-*.c` in order: one compile unit, so screens share helpers.

## Write guard
Which partitions may be written is decided the way TWRP decides what to offer, by a list, not by guessing from the
phone. `core/scripts/rb-part-class.sh` classes every partition of the phone's own disk from the device's
`partitions.conf` and RobustBoot's built-in Qualcomm rules (`core/scripts/qcom-partitions.conf`, which also cover
each name's `bak`, `_a`, `_b` copies); first match wins:

| Class | Comes from | Written |
|---|---|---|
| protected | boot chain, TrustZone, secure config | never |
| identity | IMEI/EFS, calibration, device info, `/data`'s key (oem) | only by a restore of the phone's own backup; a factory reset deletes the old key folder |
| other | the lists' `writable` and `keep` names, partitions RobustBoot made | yes |
| unknown | named by neither file | never (shown as protected) |

Partition type IDs are not used: Xiaomi marks `sbl1` as SBL1 but its copy `sbl1bak` as "basic data".

Two layers enforce it. rb-do's `guard` refuses a command on a protected, identity or unknown partition. Below it,
`rb-part-class.sh --apply` sets those partitions read-only in the kernel (`blockdev --setro`), so zip installers,
the terminal and `adb shell dd` are refused too: at start before adb (rb-init.sh), after /cache is mounted
(rb-ui-start.sh), for each new partition (rb-hotplug.sh), and when every rb-do operation ends. rb-do lifts it only
for an identity partition it restores, and for the factory reset's key folder. Whole disks stay writable for
rb-do's own table changes (which keep protected partitions in place).

A phone whose profile is `unverified` gets ordinary writes to known partitions (flash, install, format, restore,
wipe) but no partition table changes, no systems and no RobustBoot in boot. A RobustBoot on a phone it was not built
for (device tree mismatch) writes nothing. The home screen shows "Unknown partitions: left alone" when the phone has
partitions nobody named, or lacks ones the profile names (`rb-part-class.sh --missing`).
