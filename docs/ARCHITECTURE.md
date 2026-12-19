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
