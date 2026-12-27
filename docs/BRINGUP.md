# Bring-up: fetch, build, flash, repair, continue

Everything needed to go on with RobustBoot on a new computer. What to do with a finished change: [WORKFLOW.md](WORKFLOW.md). Another phone: [PORTING.md](PORTING.md).

## 1. What you need
| | |
|---|---|
| Computer | arm64 with Docker; a Mac with Apple's chip is what is used. 40 GB free, 8 GB of memory is enough. x86: not tried for the tools in the image |
| Programs | `git`, `gh`, `adb` and `fastboot` (`brew install --cask android-platform-tools`), `python3`, Docker |
| Android NDK | for the /data unlock's programs (`~/Library/Android/sdk/ndk`) |
| Phone | bootloader unlocked, and a full backup of it kept on the computer |

## 2. Fetch
```sh
mkdir robust && cd robust && mkdir -p build
git clone -b robustboot-mainline-7.4 https://github.com/srisurya97/RobustBoot
git clone https://github.com/srisurya97/RobustBrowserLite            # the browser plugin
git clone https://github.com/srisurya97/RobustOS-UbuntuTouch         # a system for it
```
All build results go to `build/`, beside the repositories:

| `build/...` | Made by |
|---|---|
| `kernel-dist/` | the kernel build |
| `rb-tools-dist/` | the static tools |
| `unlock/` | `core/unlock/build.sh` |
| `rb-ui-preview/` | `tools/ui/preview.sh`: each phone's model and pictures of all screens |
| `rb-ui-out/`, `family/` | `tools/host/build.sh`: the screens' program, the image |
| `release-<version>/` | you, for a release |

The kernel's source lives in the Docker volume `rb-mainline`, as `/k/linux-7.4`: it has files whose names differ only in capitals, which a Mac's disk
cannot hold. `kernel-mainline/build.sh` fetches it by itself.

## 3. Build
Once, in this order, in the folder `RobustBoot`:

```sh
# the build containers
docker build -t robustboot-kernel:1 tools/kernel
docker build -t robustboot-rbtools:1 tools/rb-tools

# the static tools
mkdir -p ../build/rb-tools-dist
docker run --rm -v "$PWD/tools/rb-tools:/rbtools:ro" -v rb-tools-work:/work -v "$PWD/../build/rb-tools-dist:/dist" \
    robustboot-rbtools:1 bash /rbtools/build.sh

# the kernel (fetches its source)
families/xiaomi/mi8937/kernel-mainline/build.sh

# the /data unlock's programs
core/unlock/build.sh

# UBports' key ring
curl -fo core/scripts/keys/ubports-archive-master.tar.xz https://system-image.ubports.com/gpg/archive-master.tar.xz

# each phone's model, from its backup (tools/host/rb-backup.sh)
tools/ui/preview.sh xiaomi/santoni <backup folder>
```
Every time: `tools/host/build.sh mainline`, which gives `../build/family/robustboot-mi8937-mainline-dev.img`.

- `rb-km`, one of the unlock's programs, also needs Keymaster's HIDL headers and Android libraries of the phone (`KM_DEPS`, top of
  `core/unlock/build.sh`). They cannot be published. **Keep `build/unlock`**, or take the program out of a released image (`/rb/unlock/rb-km`).
- "decrypt module: rb-tools busybox != pinned": the tools were built anew. Test the unlock on a phone, then write the new sum into
  `core/unlock/busybox.sha256`.

## 4. Flash
```sh
adb devices                                         # the serial; always use -s with more than one phone
adb -s <serial> reboot bootloader                   # or volume down + power
fastboot -s <serial> boot <image>                   # from memory, writes nothing: for anything risky
fastboot -s <serial> flash recovery <image>         # then keep it
```
- Is RobustBoot in `boot` too (the boot menu at power-up)? Home offers **update** after recovery has the new one.
- **Before every restart** look whether something runs: `adb shell '[ -L /tmp/rb-op.lock ] && echo busy || echo free'`.
- After the start, prove what runs: `adb shell 'uname -r; getprop ro.robustboot.build'`.
- adb over Wi-Fi: turn it on in RobustBoot, then `adb connect <the phone's address>:5555`.

## 5. Look and test
| | |
|---|---|
| every screen without a phone | `tools/ui/preview.sh` writes PNGs |
| every operation without a phone | `tools/sim/run.sh <image> <phone>` |
| a picture of the phone's screen, a tap | `tools/host/screen.sh`, `tools/host/tap.sh` |
| what the kernel gives, on the phone | `tools/device/smoke.sh` |
| how many starts a system needs | `tools/device/start-count.sh` |
| speed of storage, of the screens | `tools/device/bench-io.sh`, `bench-ui.sh` |
| encrypted files | `tools/device/fs-crypt-test`, only with a backup |

Logs on the phone: `/tmp/rb-start.log`, `/tmp/rb-init.log`, `/tmp/rb-ui.log`, `/tmp/rb-op.log` (the last operation); Logs, "save logs" writes all of them to a card.
After a crash the last kernel's log is in `/sys/fs/pstore`.

## 6. Repair
| What you see | What to do |
|---|---|
| a bad image from `fastboot boot` | hold power until it restarts: nothing was written |
| RobustBoot in recovery does not start | bootloader (volume down + power), `fastboot flash recovery <the last released image>` |
| the phone always starts the wrong thing | Volume Up + power: recovery. Boot, uninstall there puts a system's own boot image back |
| "DO NOT RESTART" | leave the phone on: the partition table could not be put back. The saved ones are in `/cache/robustboot/gpt/` and on the SD card (`RobustBoot-tables`) |
| a system does not start | the menu shows without a countdown; Logs holds the last start's kernel log |
| the unlock fails with -8, then -24 | restart first: only the first call after a restart says anything. Then [design/UNLOCK.md](design/UNLOCK.md) |
| adb does not see the phone though it runs | try Wi-Fi adb, another cable or port. The computer's adb server may be stuck |
| copies over USB break off | send files in pieces and compare their sha256 |
| only a vibration, USB shows Qualcomm 05c6:900E or 9008 | next section |

**The last way: Qualcomm's emergency mode (EDL).** For a phone whose first boot stage does not start, as santoni after a gap in its partition table.
1. Open the phone, connect the board's test point to ground, plug the cable in: it shows as `05c6:9008`.
2. [bkerler's edl](https://github.com/bkerler/edl) with the firehose loader of the maker's own fastboot ROM (`prog_emmc_firehose_8937_ddr.mbn`).
3. Write back only what is broken, from this phone's backup: for the partition table `gpt-primary.bin` and `gpt-backup.bin`.

So **the first backup** (`tools/host/rb-backup.sh xiaomi/santoni <serial> <folder>`) and that ROM are never deleted.

## 7. How it was ported so far
| When (2026) | Step | What made it work |
|---|---|---|
| 13 Dec | facts and a full backup of the phone; recovery experiments on the family's 4.19 kernel | reading before writing |
| 14-15 Dec | screens with LVGL, static tools, the first system started by kexec | everything measured on the phone |
| 16 Dec | santoni bricked by a deleted partition, repaired through EDL | the rule "no gap in the table" |
| 19 Dec | 0.3: a system of its own, one image for two phones | profiles: generic code names no phone |
| 20-22 Dec | /data opened with the installed Android's own Keymaster | [design/UNLOCK.md](design/UNLOCK.md) |
| 23 Dec | Linux 7.4 runs RobustBoot: 7.1.3 of msm89x7-mainline first, then Linus's 7.4 with only the needed changes | bootloader's framebuffer first, drivers one by one |
| 23-24 Dec | CPU voltage, f2fs and dm-default-key, starting other kernels cleanly | [KERNEL.md](KERNEL.md), [design/BOOT-MENU.md](design/BOOT-MENU.md) |
| 25-26 Dec | deep sleep, writable /data, touch on ugg; a full kernel for whole systems, and Ubuntu Touch on it | [RobustBoot-linux](https://github.com/srisurya97/RobustBoot-linux) |
| 27 Dec | plugins, the browser, the maker's panel values | [design/ADDONS.md](design/ADDONS.md) |

**The method**, with Claude doing the work and the owner at the phone:
1. Look for what exists: Linux, msm89x7-mainline, the maker's 4.19, 4.9 and 3.18 kernels, mailing lists. Then compare values with the maker's device tree, not with
   a similar chip's.
2. Change one thing, start it from memory, and prove which kernel runs before believing a result.
3. Make sure the phone comes back by itself: the watchdog, the kept log (ramoops), a RobustBoot in recovery that works.
4. Measure (counters, sums, pictures), and repeat: a start that worked once says little.
5. Write down cause and proof in the commit; "likely, not proven" is written like that.
