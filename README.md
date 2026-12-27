# RobustBoot

A hard-to-brick recovery and multi-boot manager for phones. RobustBoot is its own system (its own kernel build,
busybox init, adbd and the RobustUI screens), and it is **device-agnostic by design**:
everything generic lives in `core/` and `tools/`, phones that share a kernel tree share a folder under
`families/`, and each phone's own facts are one folder under `devices/<vendor>/<codename>/`.

## Version
| | |
|---|---|
| RobustBoot | **0.7.2**, 2026-12-27 ([download](https://github.com/srisurya97/RobustBoot/releases/tag/v0.7.2-mainline-7.4)); every version: [changelog.txt](changelog.txt) |
| Kernel | Linux 7.4 with our changes, [RobustBoot-linux](https://github.com/srisurya97/RobustBoot-linux) tag `v0.7.2-mainline-7.4` |
| Older kernel | Linux 4.19.325, last released with [0.7.2](https://github.com/srisurya97/RobustBoot/releases/tag/v0.7.2-linux-4.19); not developed any more |
| Plugin | [RobustBrowserLite](https://github.com/srisurya97/RobustBrowserLite) 0.1.2 |

| Phone | with Linux 7.4 | with Linux 4.19 |
|---|---|---|
| Xiaomi Redmi 4X (`xiaomi/santoni`) | tested on one phone | tested on one phone |
| Xiaomi Redmi Note 5A Prime / Y1 (`xiaomi/ugg`) | tested up to 0.7.1: screen and touch work | tested by testers |
| the family's other phones: rolex, riva, ugglite, land, prada (`xiaomi/msm89x7`) | no | general profile, not tried on a phone yet |

**For unlocked phones. Back up first.**
Web page: https://srisurya97.github.io/RobustBoot/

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
  every program; see docs/ARCHITECTURE.md

## Parts made by others
| Part | Version | License | For |
|---|---|---|---|
| [Linux](https://github.com/torvalds/linux) | 7.4 | GPL-2.0 | the kernel; its parts from [msm89x7-mainline](https://github.com/msm89x7-mainline/linux) are named there |
| [LVGL](https://github.com/lvgl/lvgl) | 9.6.0 | MIT | drawing the screens |
| [Roboto, Roboto Mono](https://fontsource.org) | as made into `core/rb-ui/src/font_*.c` | Apache-2.0 | letters |
| [adbd](https://launchpad.net/ubuntu/+source/android-tools) | 4.2.2+git20130218-3ubuntu41 | Apache-2.0 | adb; with Ubuntu's, Buildroot's and our patches |
| [BusyBox](https://busybox.net) | 1.38.0 | GPL-2.0 | init, shell and most commands |
| [zstd](https://github.com/facebook/zstd) | 1.6.0 | BSD-3-Clause or GPL-2.0 | unpacking |
| [XZ Utils](https://github.com/tukaani-project/xz) | 5.8.5 | 0BSD and GPL | unpacking |
| [LZ4](https://github.com/lz4/lz4) | 1.11.1 | BSD-2-Clause, GPL-2.0 | unpacking |
| [bzip2](https://sourceware.org/bzip2/) | 1.0.8 | bzip2 | unpacking |
| [libarchive](https://github.com/libarchive/libarchive) | 3.8.11 | BSD-2-Clause | zip, tar and other archives |
| [util-linux](https://github.com/util-linux/util-linux) | 2.42.4 | GPL-2.0-or-later | disks and mounts |
| [GPT fdisk](https://sourceforge.net/projects/gptfdisk/) | 1.0.10 | GPL-2.0 | partition tables |
| [e2fsprogs](https://e2fsprogs.sourceforge.net) | 1.47.4 | GPL-2.0 | ext4 |
| [f2fs-tools](https://git.kernel.org/pub/scm/linux/kernel/git/jaegeuk/f2fs-tools.git) | 1.16.0 | GPL-2.0 | f2fs |
| [erofs-utils](https://git.kernel.org/pub/scm/linux/kernel/git/xiang/erofs-utils.git) | 1.9.4 | GPL-2.0-or-later | erofs |
| [dosfstools](https://github.com/dosfstools/dosfstools) | 4.2 | GPL-3.0-or-later | FAT |
| [exfatprogs](https://github.com/exfatprogs/exfatprogs) | 1.4.5 | GPL-2.0 | exFAT |
| [kexec-tools](https://kernel.org/pub/linux/utils/kernel/kexec/) | 2.0.32 | GPL-2.0 | starting the systems |
| [iptables](https://www.netfilter.org/projects/iptables/) | 1.8.13 | GPL-2.0 | blocking computers, plugins' network rule |
| [wpa_supplicant](https://w1.fi/wpa_supplicant/) | 2.11 | BSD-3-Clause | Wi-Fi |
| [libnl](https://github.com/thom311/libnl) | 3.11.0 | LGPL-2.1 | in wpa_supplicant |
| [GnuPG 1 (`gpgv`)](https://gnupg.org) | 1.4.23 | GPL-3.0-or-later | signatures |
| [musl](https://musl.libc.org) | Alpine Linux 3.22's | MIT | the C library in every program |
| [UBports' key ring](https://system-image.ubports.com/gpg/) | fetched for the build | - | checking Ubuntu Touch downloads |

The versions, addresses and checksums that count are in [versions.lock](tools/rb-tools/versions.lock) and [LVGL's](core/rb-ui/versions.lock). Build containers: Debian 13 with clang 19 and
Rust 1.85 (kernel), Alpine 3.22 (everything else). People and projects behind it: [CREDITS.md](CREDITS.md).

## Folders
| Path | What |
|---|---|
| `core/` | the generic part: names no phone |
| `core/init/` | the start: busybox init's table, system start, partition links, adb |
| `core/scripts/` | every operation: `rb-do.sh` with one file for each topic in `rb-do.d/`; Wi-Fi, starting a system, plugins, partition classes; `keys/`: public keys |
| `core/rb-ui/` | the screens (C, LVGL), one file each in `src/screens/` |
| `core/rb-*/` | small programs: super partitions (`rb-lp`), Android properties (`rb-props`), device trees for started systems (`rb-fdt`), fastbootd, sideload, sandbox for plugins (`rb-addon`), backups (`rb-pack`), sparse images, checksums, restart, f2fs resize |
| `core/unlock/` | opening an encrypted /data |
| `core/kernel/` | kernel options every phone needs |
| `families/<vendor>/<family>/` | what phones of one kernel share: `family.env`, `kernel-mainline/` (7.4), `kernel/` (4.19), `rootfs/`, `wifi/` |
| `devices/<vendor>/<codename>/` | one phone: `device.env` (profile), `partitions.conf` (what may be written), `NOTES.md` (facts); `_template/` to start from |
| `tools/host/` | on the computer: build an image, back up a phone, see its screen |
| `tools/device/` | on the phone: facts, tests, measuring |
| `tools/sim/` | every operation on a simulated phone |
| `tools/kernel/`, `tools/rb-tools/`, `tools/ui/`, `tools/addon/` | building the 4.19 kernel, the static tools, fonts and pictures of the screens, plugins |
| `tools/lib/device.sh`, `tools/check-devices.sh` | reading profiles; the check that runs with every push |
| `site/` | the web page |
| `docs/` | the documents, below; `docs/templates/` for releases |
| `.github/workflows/` | the check, publishing the web page |

## Documents
| I want to | Read |
|---|---|
| fetch, build, flash, repair, know how it came to be | [docs/BRINGUP.md](docs/BRINGUP.md) |
| know which branch, how to merge, tag and release | [docs/WORKFLOW.md](docs/WORKFLOW.md) |
| understand how it is built up | [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) |
| add a phone | [docs/PORTING.md](docs/PORTING.md) |
| add a plugin, a screen, an operation, a system | [docs/HOW-TO.md](docs/HOW-TO.md) |
| know what is pending | [docs/TODO.md](docs/TODO.md) |
| write release notes | [docs/templates/](docs/templates/RELEASE-FILES.md) |
| all others, by subject | [docs/README.md](docs/README.md) |

## License
RobustBoot is free software under the [GNU General Public License, version 2](LICENSE): use it, change it, share it, and pass
your changes on under the same terms. It comes without any warranty. Parts made by others keep their own licenses.

Made by srisurya (@VSS997); testing on the Redmi Note 5A Prime: @adiyat580. [All credits](CREDITS.md).
