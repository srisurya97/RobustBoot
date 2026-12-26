# RobustBoot

A hard-to-brick recovery and multi-boot manager for phones. RobustBoot is its own system (its own kernel build,
busybox init, adbd and the RobustUI screens), and it is **device-agnostic by design**:
everything generic lives in `core/` and `tools/`, phones that share a kernel tree share a folder under
`families/`, and each phone's own facts are one folder under `devices/<vendor>/<codename>/`.

| Phone | RobustBoot with Linux 7.4 | with Android's 4.19 kernel |
|---|---|---|
| Xiaomi Redmi 4X (`xiaomi/santoni`) | tested on one phone | tested on one phone |
| Xiaomi Redmi Note 5A Prime / Y1 (`xiaomi/ugg`) | touch fix since 0.6.2, not tried on the phone yet | tried by testers; 0.6.2 and later not yet |
| the family's other phones: rolex, riva, ugglite, land, prada (`xiaomi/msm89x7`) | no | general profile since 0.7.1, not tried on a phone yet |

**It is a test version, for unlocked phones, at your own risk.** Back up first.
Web page: https://srisurya97.github.io/RobustBoot

## What it does
- **Boot menu** for several systems on one phone; a system starts without its image being written to `boot` or `recovery`
- **Install** ROMs into the phone's partitions or into partitions of their own, choose what a zip may write
- **Backup and restore** of whole partitions, compressed, checked after writing
- **Unlock** Android's encrypted storage with its PIN, pattern or password
- **Files**: copy, move, rename, delete; SD card, USB drives, NTFS; view text, look into archives,
  extract, zip
- **Add-ons**, installed from a zip and run in a sandbox: a browser with downloads is the first; see docs/design/ADDONS.md
- **adb** over USB and Wi-Fi with a root shell: push and pull, sideload, a list of connected computers with blocking
- **From a computer**: fastbootd (partitions inside super too), the phone's screen in a browser, the SD card as a USB drive
- **A write guard**: bootloader, TrustZone and the phone's identity (IMEI, calibration) are read-only in the kernel, for
  every program; see docs/design/ARCHITECTURE.md

Every feature by topic: https://srisurya97.github.io/RobustBoot/#features

## Hardware RobustBoot uses
What a phone must offer for each RobustBoot feature, with the profile keys that describe it. When adding a phone,
go down this list with `tools/device/collect-facts.sh` output: a missing row means that feature is off on that
phone, not that RobustBoot cannot run. ✅ measured on the phone · 📄 from its sources, to confirm · ❌ missing.

| Area | What RobustBoot needs | Profile keys / kernel | santoni | ugg |
|---|---|---|---|---|
| CPU | arm64 (rb-tools and RobustUI are built per CPU target) | `ARCH`, `RB_TOOLS_ARCH`, `RB_TOOLS_MARCH` | ✅ msm8940 | 📄 msm8940 |
| Bootloader | starts a header-v0 boot image; `fastboot boot` from RAM; restart reasons `recovery`, `bootloader`; a ramdisk size limit | `BOOT_*`, `FASTBOOT_BOOT_WORKS`, `RAMDISK_END_MAX` | ✅ LK | 📄 LK, limit to measure |
| Internal storage | one disk with a GPT, partition names (by-name), dynamic partitions in super | `DISK`, `BYNAME`, `SECTOR_SIZE`, `SUPER_METADATA_PART`, partitions.conf | ✅ eMMC, 51 partitions | ✅ eMMC, 52 partitions (tester's list, 2026-12-19) |
| SD card | the card slot (Qualcomm kernels add it after `/sys/kernel/sdhci_msm/add_host`) | `STORAGE_SD` | ✅ | 📄 |
| Display | a framebuffer (`/dev/fb0`, double buffered), its pixel format; blank/unblank | `DISPLAY_BACKEND`, `DISPLAY_DEVICE`, `DISPLAY_PIXEL_FORMAT` | ✅ 720×1280 RGBX | ✅ (tester) |
| Brightness | an LED class device for the backlight; optionally the LED that really drives the panel | `DISPLAY_BRIGHTNESS_PATH`, `DISPLAY_MAX_BRIGHTNESS`, `DISPLAY_BACKLIGHT_LED` | ✅ lcd-backlight + wled | 📄 lcd-backlight (DSI commands) |
| Touchscreen | an evdev multitouch device (ABS_MT_POSITION_X/Y, INPUT_PROP_DIRECT); found by name, else any direct-touch device | `INPUT_TOUCH_NAME`, `INPUT_IGNORE` | ✅ fts_ts-mi8937 | goodix-ts or fts: ✅ on 4.19 (tester); 7.4: fix in 0.6.2, to confirm |
| Keys | Volume Up/Down and Power as input devices (menu without touch, power-up keys) | `INPUT_KEYS_NAMES` | ✅ qpnp_pon, gpio_keys | 📄 |
| USB to a computer | a USB device controller (UDC) with configfs gadgets and FunctionFS: adb | kernel: `USB_CONFIGFS_F_FS` | ✅ msm_hsusb | 📄 |
| USB host (OTG) | USB keyboard and mouse, USB drives | kernel: `USB_HID`, `HIDRAW`, `USB_STORAGE`; `STORAGE_USB` | ✅ USB stick (7.4) | 📄 |
| Wi-Fi | a driver that comes up without Android (firmware from the modem partition, calibration from persist, a firmware loader for its requests), wpa_supplicant | `WIFI_DRIVER`, `WIFI_IFACE`, `WIFI_FW_*`, wifi/ | ✅ WCNSS pronto | ✅ scan (tester) |
| Battery | power_supply `battery` (capacity, status) | — | ✅ | 📄 |
| Kernel | devtmpfs, configfs, device-mapper (linear), loop, ext4, f2fs, vfat, exfat, erofs, ntfs; kexec, which starts the systems; pstore/ramoops for logs across a restart | core/kernel/robustboot-common.config | ✅ | 📄 same kernel |
| /data unlock | TrustZone Keymaster and Gatekeeper, reached through the installed OS's vendor stack | docs/design/UNLOCK.md | ✅ | 📄 |
| Not used | camera, audio, modem, sensors, GPU, notification LED | — | | |

## Documents
[docs/README.md](docs/README.md) lists them all: how we work, how it is built up, and the kernel. To add a phone,
start with [docs/workflow/PORTING.md](docs/workflow/PORTING.md); to change something, with [CONTRIBUTING.md](CONTRIBUTING.md).

## Building
On a computer with Docker. The results go to `../build`, beside this folder.

| Once | How |
|---|---|
| the tools in the image | `tools/rb-tools/build.sh` |
| the kernel | 4.19: `tools/kernel/run.sh xiaomi/santoni sync`, then `build robustboot`. Mainline: `families/xiaomi/mi8937/kernel-mainline/build.sh` |
| the /data unlock programs | `core/unlock/build.sh`, with the Android NDK ([docs/design/UNLOCK.md](docs/design/UNLOCK.md)) |
| the phones' models | `tools/ui/preview.sh <vendor/codename> <backup folder>`, once for each phone of the family |
| UBports' public key ring | the build names the file and the command |

Then `tools/host/build.sh mainline` or `tools/host/build.sh 4.19`.

## Branches and releases
Work happens on a branch for one Linux version, `robustboot-mainline-7.4` today, in this repository and in the kernel's
([RobustBoot-linux](https://github.com/srisurya97/RobustBoot-linux)). What is tested is merged forward, never back:

```
RobustBoot   robustboot-mainline-<ver> ──► main ──► tag
its kernel   robustboot-mainline-<ver> ──► robustboot-mainline ──► tag
```

Which branch a change goes on, the commands and a new Linux version: [docs/workflow/GIT-FLOW.md](docs/workflow/GIT-FLOW.md).
From finished work to a published image: [docs/workflow/RELEASING.md](docs/workflow/RELEASING.md).

## Layout
| Path | What |
|---|---|
| `core/` | generic parts: `init/` (busybox init), `scripts/` (`rb-do.sh`: every operation that writes, by topic in `rb-do.d/`; Wi-Fi, launch), `rb-ui/` (screens), C tools (`rb-lp`, `rb-props`, `rb-reboot`, `rb-f2fs`), `kernel/robustboot-common.config` |
| `families/<vendor>/<family>/` | what phones of one kernel tree share: `family.env`, `kernel/`, `rootfs/`, `wifi/` |
| `devices/<vendor>/<codename>/` | one phone: `device.env` (profile), `partitions.conf` (policy), `NOTES.md`, optional overrides |
| `devices/_template/` | starting point for a new phone |
| `tools/lib/device.sh` | the profile API every tool uses (load, validate, partition classes, phone verification) |
| `tools/host/rb-backup.sh` | RBF backup over adb: `rb-backup.sh <vendor/codename> <serial> <dir>` |
| `tools/kernel/run.sh` | kernel `sync` / `build rom|robustboot` / `diff` for a device (one kernel per family) |
| `tools/host/build.sh` | screens and family image in one go, with the kernel you name: `mainline` (Linux 7.4) or `4.19` (Android's) |
| `tools/host/make-image.sh` | builds a device's RobustBoot image, or one image for a whole family |
| `tools/sim/run.sh` | every operation on a simulated phone, with a finished image: before it goes to a real one |
| `tools/device/smoke.sh`, `start-count.sh` | on the phone: does everything the kernel gives work; how many attempts a system's start needs |
| `tools/device/collect-facts.sh` | read-only facts from a phone, for a new profile |
| `tools/rb-tools/` | static upstream tools per CPU target, and the on-device test |
| `tools/check-devices.sh` | framework checks (also run by CI on every push) |
| `site/` | the web page, https://srisurya97.github.io/RobustBoot |
| `.github/workflows/` | `check`, `pages` |
| `docs/` | [the documents](docs/README.md): workflow, design, kernel |

## License
RobustBoot is free software under the [GNU General Public License, version 2](LICENSE): use it, change it, share it, and pass
your changes on under the same terms. It comes without any warranty. Parts made by others keep their own licenses: the
kernels and BusyBox (GPL-2.0), LVGL (MIT), adbd (Apache-2.0), the Montserrat and Roboto fonts, and the tools that
`tools/rb-tools/versions.lock` lists with their sources.

## Credits
Made by srisurya (@VSS997), who also develops and tests on the Redmi 4X (santoni). Testing on the Redmi Note 5A Prime (ugg) and help with fine-tuning: @adiyat580.

Mi-Thorium / 0xCAFEBABE (Mi8937 kernel and device trees), LineageOS, BusyBox, LVGL, the Android adbd (Ubuntu and
Buildroot patches), TeamWin (TWRP, which RobustBoot was first built on). The kernel and BusyBox are GPL-2.0.
