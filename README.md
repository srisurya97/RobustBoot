# RobustBoot

A hard-to-brick recovery and multi-boot manager for phones. RobustBoot is its own system (its own kernel build,
busybox init, adbd and the RobustUI screens), and it is **device-agnostic by design**:
everything generic lives in `core/` and `tools/`, phones that share a kernel tree share a folder under
`families/`, and each phone's own facts are one folder under `devices/<vendor>/<codename>/`.

| Phone | RobustBoot with Linux 7.4 | with Linux 4.19 (older, 0.7.1) |
|---|---|---|
| Xiaomi Redmi 4X (`xiaomi/santoni`) | tested on one phone | tested on one phone |
| Xiaomi Redmi Note 5A Prime / Y1 (`xiaomi/ugg`) | tested up to 0.7.1: screen and touch work | tested by testers |
| the family's other phones: rolex, riva, ugglite, land, prada (`xiaomi/msm89x7`) | no | general profile, not tried on a phone yet |

**For unlocked phones. Back up first.**
Web page: https://srisurya97.github.io/RobustBoot/ · what changed: [changelog.txt](changelog.txt)

## What it does
- **Boot menu** for several systems on one phone; a system starts without its image being written to `boot` or `recovery`
- **Install** ROMs into the phone's partitions or into partitions of their own, choose what a zip may write
- **Backup and restore** of whole partitions, compressed, checked after writing
- **Unlock** Android's encrypted storage with its PIN, pattern or password
- **Files**: copy, move, rename, delete; SD card, USB drives, NTFS; view text, look into archives,
  extract, zip
- **Plugins**, installed from a zip and run in a sandbox: a browser with downloads is the first; see docs/design/ADDONS.md
- **adb** over USB and Wi-Fi with a root shell: push and pull, sideload, a list of connected computers with blocking
- **From a computer**: fastbootd (partitions inside super too), the phone's screen in a browser, the SD card as a USB drive
- **A write guard**: bootloader, TrustZone and the phone's identity (IMEI, calibration) are read-only in the kernel, for
  every program; see docs/design/ARCHITECTURE.md

## Documents
[docs/README.md](docs/README.md) lists them all: how we work, how it is built up, and the kernel. To add a phone,
start with [docs/workflow/PORTING.md](docs/workflow/PORTING.md); to change something, with [CONTRIBUTING.md](CONTRIBUTING.md).

## Building
On a computer with Docker. The results go to `../build`, beside this folder.

| Once | How |
|---|---|
| the tools in the image | `tools/rb-tools/build.sh` |
| the kernel | `families/xiaomi/mi8937/kernel-mainline/build.sh`; the older one: `tools/kernel/run.sh xiaomi/santoni sync`, then `build robustboot` |
| the /data unlock programs | `core/unlock/build.sh`, with the Android NDK ([docs/design/UNLOCK.md](docs/design/UNLOCK.md)) |
| the phones' models | `tools/ui/preview.sh <vendor/codename> <backup folder>`, once for each phone of the family |
| UBports' public key ring | the build names the file and the command |

Then `tools/host/build.sh mainline` (or `4.19`): the screens and one image for the whole family. How an image is put together:
[docs/design/ARCHITECTURE.md](docs/design/ARCHITECTURE.md).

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
| `tools/host/build.sh` | screens and family image in one go, with the kernel you name: `mainline` (Linux 7.4) or `4.19` |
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
