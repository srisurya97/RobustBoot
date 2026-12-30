# Adding a device to RobustBoot

RobustBoot is a system of its own ([ARCHITECTURE.md](ARCHITECTURE.md)). That keeps a port small: a phone needs a **kernel that boots it**
and a **profile of facts**, nothing else.

## The rule
Generic code never names a device. If a script or C file needs a fact about a phone, that fact becomes a profile
key and the code reads it. `tools/check-devices.sh` enforces this (CI runs it on every push).

| Generic (`core/`, `tools/`) | Family (`families/<vendor>/<family>/`) | Device (`devices/<vendor>/<codename>/`) |
|---|---|---|
| init, adbd, props, rb-do operations, RobustUI, backup format, write guard logic | what every phone of one kernel tree shares: kernel recipe, boot header, Wi-Fi, display stack, storage | what only this phone has: identity, device tree name, touch and key names, bootloader quirks, backlight |

## Families
Many phones share one kernel tree with every member's device tree appended to the kernel; the bootloader picks the
right one by board id. Such phones form a **family**: one `family.env`, one kernel, one build of the shared files.
A member's `device.env` says `RB_FAMILY=<vendor>/<family>` and holds only its own facts. The loader
(`tools/lib/device.sh`) reads the family first and the device over it: **the device wins**. Files are found the
same way (`rb_file`): the device's own copy, else the family's. A phone with no family puts everything in its
device folder.

Example: `families/xiaomi/mi8937` (Mi-Thorium's unified msm8917/8937/8940 trees) with members `xiaomi/santoni`
(Redmi 4X), `xiaomi/ugg` (Redmi Note 5A Prime), `xiaomi/ugglite` (Redmi Note 5A, not tried) and `xiaomi/msm89x7`, the general profile for its other phones (4.19 image only).

Members of a unified family often report the same product name (the Mi8937 ROM says `Mi8937_4_19` on all of them),
so a member must set `DEVICE_DT_COMPATIBLE`: the device tree's compatible string, read from
`/proc/device-tree/compatible`, is what tells them apart. Tools and the phone refuse to write partitions when it
does not match.

## Files
| File | In | Purpose |
|---|---|---|
| `family.env` | family | shared keys; `RB_FAMILY_ID` must equal the folder path |
| `device.env` | device | the profile: plain `KEY=value` lines, no commands. Required keys: `RB_REQUIRED_KEYS` in `tools/lib/device.sh` |
| `partitions.conf` | either | `protected`, `identity`, `writable`, `backup-first`, `skip`, `linked` (one set per line), `keep`; only the vendor's extras: Qualcomm's standard names are built in (`core/scripts/qcom-partitions.conf`) |
| `kernel/companions.list` | either | extra kernel source repos (`repo`) and links (`link`) |
| `kernel/robustboot-family.config` | family | kernel options for every member, after `core/kernel/robustboot-common.config` |
| `kernel/robustboot-device.config` | device | options for one member, applied last |
| `kernel/patches/*.patch` | either | applied to the RobustBoot kernel only (family's first) |
| `kernel/reference/` | either | configs taken from a phone, for `tools/kernel/run.sh <id> diff` |
| `rootfs/` | either | files added to the ramdisk at the same path (device's over family's), e.g. `system/etc/recovery.fstab` |
| `wifi/` | either | Wi-Fi config files (`WCNSS_qcom_cfg.ini`...) copied to `/rb/wifi` |
| `NOTES.md` | device | measured facts and quirks, with dates and sources |

The image carries the merged profile as `/rb/device.env` (one line per key), so scripts on the phone never deal with
families.

## Keys
Every key is documented where it is used in `devices/_template/device.env`. The ones a port nearly always sets:

| Key | What | Where to read it |
|---|---|---|
| `DEVICE_MATCH` | product names any of which must match `ro.product.device` / `ro.build.product` | `getprop` |
| `DEVICE_REQUIRED_PARTS` | GPT names that must exist | `ls /dev/block/by-name` |
| `DEVICE_DT_COMPATIBLE` | a compatible string only this phone's device tree has | `/proc/device-tree/compatible` |
| `DEVICE_STATUS` | `unverified` until a real phone confirmed the profile: partition writes are refused | you |
| `DISK`, `SECTOR_SIZE`, `SUPER_METADATA_PART` | the main disk, its sector size, the partition with the dynamic-partition metadata | `/proc/partitions`, `/sys/block/*/queue` |
| `BOOT_PAGESIZE`, `BOOT_*_ADDR`, `BOOT_CMDLINE` | boot image header and kernel command line for RobustBoot's own image | the stock boot image header, `/proc/cmdline` |
| `RAMDISK_END_MAX` | the highest address the bootloader accepts for the ramdisk end (found by RAM tests) | tests |
| `INPUT_TOUCH_NAME` | touchscreen input names, comma-separated (RobustUI also falls back to any direct-touch device) | `/proc/bus/input/devices` |
| `INPUT_KEYS_NAMES` | input devices with the hardware keys | same |
| `DISPLAY_*` | framebuffer, pixel format, brightness file, optional `DISPLAY_BACKLIGHT_LED` | `/sys/class/graphics/fb0`, `/sys/class/leds` |
| `WIFI_*` | driver kind, interface, partitions with firmware and calibration | `/sys/class/net`, dmesg |
| `KERNEL_*` | kernel repo, commit, defconfig, fragments (family, usually) | the ROM's kernel build |

## What RobustBoot uses of a phone
Go down this list with the output of `tools/device/collect-facts.sh`: a missing row means that feature is off on that phone, not that RobustBoot
cannot run. What is measured on a phone is in its `NOTES.md`.

| Area | What RobustBoot needs | Profile keys / kernel |
|---|---|---|
| CPU | arm64 (rb-tools and RobustUI are built per CPU target) | `ARCH`, `RB_TOOLS_ARCH`, `RB_TOOLS_MARCH` |
| Bootloader | starts a header-v0 boot image; `fastboot boot` from RAM; restart reasons `recovery`, `bootloader`; a ramdisk size limit | `BOOT_*`, `FASTBOOT_BOOT_WORKS`, `RAMDISK_END_MAX` |
| Internal storage | one disk with a GPT, partition names (by-name), dynamic partitions in super | `DISK`, `BYNAME`, `SECTOR_SIZE`, `SUPER_METADATA_PART`, partitions.conf |
| SD card | the card slot (Qualcomm's 4.19 adds it after `/sys/kernel/sdhci_msm/add_host`) | `STORAGE_SD` |
| Display | a framebuffer (`/dev/fb0`), its pixel format; blank/unblank | `DISPLAY_BACKEND`, `DISPLAY_DEVICE`, `DISPLAY_PIXEL_FORMAT` |
| Brightness | an LED class or backlight device; optionally the LED that really drives the panel | `DISPLAY_BRIGHTNESS_PATH`, `DISPLAY_MAX_BRIGHTNESS`, `DISPLAY_BACKLIGHT_LED` |
| Touchscreen | an evdev multitouch device (ABS_MT_POSITION_X/Y, INPUT_PROP_DIRECT); found by name, else any direct-touch device | `INPUT_TOUCH_NAME`, `INPUT_IGNORE` |
| Keys | Volume Up/Down and Power as input devices (menu without touch, power-up keys) | `INPUT_KEYS_NAMES` |
| USB to a computer | a USB device controller (UDC) with configfs gadgets and FunctionFS: adb | kernel: `USB_CONFIGFS_F_FS` |
| USB host (OTG) | USB keyboard and mouse, USB drives | kernel: `USB_HID`, `HIDRAW`, `USB_STORAGE`; `STORAGE_USB` |
| Wi-Fi | a driver that comes up without Android (firmware from the modem partition, calibration from persist), wpa_supplicant | `WIFI_DRIVER`, `WIFI_IFACE`, `WIFI_FW_*`, wifi/ |
| Battery | power_supply `battery` (capacity, status) | - |
| Kernel | devtmpfs, configfs, device-mapper (linear), loop, ext4, f2fs, vfat, exfat, erofs, ntfs; kexec, which starts the systems; pstore/ramoops for logs across a restart; user and process namespaces for plugins | core/kernel/robustboot-common.config |
| /data unlock | TrustZone Keymaster and Gatekeeper, reached through the installed OS's vendor stack | docs/design/UNLOCK.md |
| Not used | camera, audio, modem, sensors, GPU, notification LED | - |

## Steps
1. **Facts from the real phone**: `tools/device/collect-facts.sh > facts.txt` with the phone on adb (Android or any
   recovery). It only reads, and masks serials, IMEIs and MAC addresses. Never copy a value from another phone
   unless the family shares it.
2. Is the phone part of an existing family (same kernel tree, its device tree inside that kernel)? Then
   `cp -R devices/_template devices/<vendor>/<codename>`, set `RB_FAMILY`, and keep only what differs. Otherwise
   also create `families/<vendor>/<family>/family.env`, or put everything in the device folder.
3. Start with `DEVICE_STATUS=unverified`. When unsure whether a partition is boot chain or TrustZone, mark it
   `protected`: that mistake is harmless.
4. `tools/check-devices.sh` must say `ALL OK`.
5. **Full backup** before anything else: `tools/host/rb-backup.sh <vendor>/<codename> <serial> <dir>` (it first
   verifies the phone matches). Keep it off git: it holds the phone's identity data.
6. Kernel, one per family. Linux itself, when it has the phone's device tree: as `families/xiaomi/mi8937/kernel-mainline/`
   ([KERNEL.md](KERNEL.md)). Else the maker's: `tools/kernel/run.sh <id> sync`, `build rom`, `diff rom` (the ROM profile must
   reproduce the phone's config), then `build robustboot`; the result is in `build/kernel-dist/<family>/robustboot/`.
7. rb-tools for the CPU target (an existing bundle works when `RB_TOOLS_ARCH`/`RB_TOOLS_MARCH` match) and RobustUI
   (`core/rb-ui/build.sh`).
8. Image: `tools/host/make-image.sh <vendor>/<codename> <Image.gz-dtb> <rb-ui> <model.txt> <out.img>`. A family
   member also goes into the family image (`<vendor>/<family>`, docs/ARCHITECTURE.md): `DEVICE_DT_COMPATIBLE` is
   how that image tells the phones apart, so it must be the device tree's own name.
9. **RAM test first**: `fastboot boot <out.img>`. Check screen, touch, keys, adb, Wi-Fi scan, Storage. Only then
   flash it to recovery, and only then set `DEVICE_STATUS=verified`.

## Changing the framework
- New generic behaviour goes in `core/` or `tools/`. If it needs a per-device fact, add a key with a safe default,
  document it in `devices/_template/device.env`, and set it in every family or device that needs another value.
- Recipes for screens, operations and tools: [HOW-TO.md](HOW-TO.md). What holds for any change: [CONTRIBUTING.md](../CONTRIBUTING.md).
