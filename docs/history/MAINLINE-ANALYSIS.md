# A mainline kernel for RobustBoot: the analysis, and the first results

> History, kept as written: the analysis of 2026-12-19, before the first build, and what the first builds showed until
> 2026-12-24. Much of it has changed since. The present state is in docs/kernel/MAINLINE.md.

## First results
**Status 2026-12-23**: official Linux **7.4** starts on santoni from RAM (`fastboot boot`) with the same RobustBoot as 4.19.
Our patches: branch `robustboot-mainline-7.4` of github.com/srisurya97/RobustBoot-linux, which is Linus's v7.4 and ours on top
(`robustboot-mainline` there always has the newest; its history begins with 7.1.3 on the msm89x7 fork). Kernel: `families/xiaomi/mi8937/kernel-mainline/build.sh`
(needs the Docker image of the Dockerfile there: Linux has Android's Binder only in Rust now). Image:
`tools/host/build.sh mainline` (`tools/host/build.sh 4.19` for the releases' kernel): the kernel is chosen by name.

| Seen working on santoni | Not working, or not tried |
|---|---|
| adb over USB, eMMC (HS400), SD card, /cache, super and its partitions, write guard |  |
| RobustBoot's screens on the bootloader's framebuffer, right colours, touch, keys, brightness | Wi-Fi speed: 0.3 MB/s (4.19: 0.7), measured once, weak signal |
| all 8 cores with speed control, cores off and on | charging, USB host: not tried |
| Wi-Fi: joins the saved network at start, address, wireless adb, 10 ms answers | charging speed; the watchdog |
| battery level, temperatures, cable detection | ugg: release 3 flashed by a tester (2026-12-25) and works; no log or details of single functions yet |
| 2026-12-24: full backup and restore, installing a ROM, PIN, pattern and password, NTFS, the SD card as a USB drive | the display driver, the graphics chip: not there yet |
| 2026-12-24: starting Android (4.19) and Sailfish OS (3.18) by kexec; fastbootd over USB, writing inside super too | fastbootd: `flashall`, `update`, Windows |
| ready 4 s after the kernel starts | |
| /data and its files unlocked, read-only: 7999 files the same as on 4.19 | |

- Splash memory is at 0x90000000 (picture at 0x90001000) in the Android tree too; `splash_region@83000000` is only a name.
- The bootloader leaves CPU cluster 0 (CPUs 1-4 here) on the 19.2 MHz crystal and its PLL without outputs. The clock
  drivers knew neither: a loop took 78 s there instead of 1. Two patches in the kernel branch; worth offering to msm89x7.
- Tests 3 and 4 froze the phone: a mistake in the first version of that patch (it used the clock's name before the
  clock was registered: `clk_hw_get_name` in the saved crash log), not the PLL. Since then `oops=panic panic=10` and a watchdog started early.
- The kernel waited 10 s for suppliers without a driver: `deferred_probe_timeout=1`. Init may now run before the eMMC is
  found: rb-init.sh waits for it.
- No computer saw the phone after some replugs: adbd reopens ep0, the kernel detaches the gadget, and rb-adbd.sh attached
  it only once. Not a mainline problem: the 4.19 releases have the same script.
- Wi-Fi: rb-wifi.sh starts the remoteproc with the modem partition's firmware. The driver gets no MAC address from this
  bootloader: rb-wifi.sh keeps the one 4.19 uses in /cache/robustboot/wifi/address, else makes one from the serial number.
- CPU, same image contents on both kernels: a loop 3.1 s (4.19: 3.2) on the fast cores and 4.0 s (4.1) on the others;
  SHA-256 of 64 MB 1.80 s (1.81) and 2.30 s (2.31). The kernels number the cores differently: 0, 5-7 are fast here, 0-3 on 4.19.
- Rules: `fastboot boot` only, never flashed; 4.19 RobustBoot stays in boot and recovery, and releases are built with 4.19.

### 7.4 on santoni, 2026-12-23
| Check | Result |
|---|---|
| `tools/device/smoke.sh`, the same RobustBoot on 7.4 and on 4.19 | 0 failed on both; Wi-Fi skipped |
| /data and its files, read-only | 8230 files, the same as on 4.19 |
| `fs-crypt-test`: 4.19, 7.4, 4.19, 7.4, 4.19 | every hand-over right, three power cuts recovered, blocks moved while locked right, fsck clean |
| CPU | as 7.1 and 4.19 |
| Wi-Fi | the chip starts and scans; no network in range that day (none on 4.19 or 7.1 either): joining not seen on 7.4 |
| not tried | the real /data read-write, PIN, kexec, charging current, USB host, backup/install/wipe/flash, ugg |

### The whole phone: known problems, and what is done (2026-12-23, nothing of it seen on a phone yet)
Sources: postmarketOS's wiki page of santoni (camera and GPS broken, flash partial), the issues and pull requests of
codeberg.org/msm89x7-mainline/linux.

| Problem | Now |
|---|---|
| cameras: not described for santoni | rear S5K3L8 and front OV5675 (ofilm), with santoni's pins from Android's tree. No driver for the other factory's OV13855 and S5K5E8 |
| no CPU ever slept: idle states incomplete, cpuidle did not register | on in RobustBoot since 2026-12-25: pull request 64 (Devon Openheim) and one fix of ours, "CPU deep sleep" below |
| CPU voltage, heat | "long loads" below |
| GPS | the modem's memory for it (memshare) is on; needs a trial and a user-space part |
| flash | LED works by itself; not tied to the camera (v4l2), as upstream |
| video codec | crashes known on msm8937 (issue 21) |
| bus speeds (interconnect) | driver there, not wired up (issue 27) |
| ugg: screen | no panel driver in msm89x7-mainline yet: bootloader's framebuffer only |

## The analysis
Question: can RobustBoot run on a mainline Linux kernel instead of Mi-Thorium's Android 4.19, first on santoni, and
what would it cost? The analysis below was written before the first build; facts marked *phone* were read from santoni (0.3.1, 4.19).

## Where mainline stands for this family
| Source | What it has |
|---|---|
| Linux upstream (v7.4-rc7) | `msm8937.dtsi` and one board, `msm8937-xiaomi-land.dts` (Redmi 3S). No `msm8940.dtsi`, no santoni, no ugg. Land's display is only `simple-framebuffer` |
| [msm89x7-mainline/linux](https://github.com/msm89x7-mainline/linux), branch `msm89x7/7.1.3` (pushed 2026-12-14; what postmarketOS's `linux-postmarketos-qcom-msm89x7` builds) | `msm8940.dtsi`, `msm8940-xiaomi-santoni.dts`, `msm8940-xiaomi-ugg.dts`; santoni panel drivers (hx8394f-boe, ili9881c-ebbg, ili9881c-ebbgdjn); PMI8950 charger (`qcom-smbchg`) and fuel gauge (`pmi8994_fg`); WLED; modem, audio, GPU, Venus |

The fork is the base to use: upstream lacks the SoC variant (MSM8940) and both phones.

## What RobustBoot needs, on mainline (README "Hardware RobustBoot uses")
| Need | 4.19 today | Mainline (fork 7.1.3) | Work for RobustBoot |
|---|---|---|---|
| Start from the stock bootloader | ✅ | santoni dts has `qcom,msm-id` (MSM8940) and `qcom,board-id <0x1000b 1>, <0x2000b 1>` = *phone*'s. *Phone*'s tree also has `qcom,pmic-id <0x10019 0x10011 0 0>`, the fork's not | add pmic-id if LK will not pick the tree; header v0 `Image.gz-dtb` as today. RAM test first |
| Display | MDSS fbdev, continuous splash | DRM/MSM + panel driver, or `simple-framebuffer` | see "Display" below |
| Touch | `fts_ts-mi8937` | `edt,edt-ft5406` (edt-ft5x06 driver) | new `INPUT_TOUCH_NAME` |
| Keys | qpnp_pon, gpio_keys | pm8941-pwrkey/resin, gpio-keys | new `INPUT_KEYS_NAMES` |
| USB adb | msm_hsusb, configfs FunctionFS | ChipIdea `ci_hdrc` + femto PHY, configfs FunctionFS | rb-adbd.sh takes the first UDC: likely nothing |
| USB host (OTG, HID) | ✅ | ChipIdea host mode; role switch from the charger's USB-ID | to test |
| eMMC, SD card | sdhci-msm (+ `add_host` for the SD slot) | sdhci-msm, both slots probe by themselves | the `add_host` write is skipped (no file) |
| Partitions, super | ✅ | same block layer, dm-linear | nothing |
| Wi-Fi | prima (WCNSS) + firmware | wcn36xx + remoteproc `qcom_wcnss`: `wcnss.mdt` from the modem partition, NV from the installed system, nl80211 | rb-wifi.sh: no `/dev/wcnss_wlan` / `wlan.ko` steps; firmware path to the mounted modem partition |
| Battery % and charging | ✅ | smbchg + fg (fork only) | battery path names |
| Brightness | LED class `lcd-backlight` | backlight class (`qcom-wled`) | `DISPLAY_BRIGHTNESS_PATH` |
| kexec "Start it now" | 4.19 → 4.19 ✅ | mainline → Android 4.19: unknown | see "Starting systems" |
| /data unlock | QSEECOM, Keymaster | no `/dev/qseecom` | done: "/data unlock" below |
| pstore logs | ramoops ✅ | ramoops ✅ | the blind first test relies on it |

## Display: the main choice
*Phone*: the stock bootloader turns the panel on and says which one on the command line
(`mdss_mdp.panel=1:dsi:0:qcom,mdss_dsi_ili9881c_ebbgDJN_720p_video:...`); its splash memory is `splash_region@83000000`.
1. **simple-framebuffer** (first step): the kernel keeps drawing into the memory the bootloader's splash uses. No panel
   driver, works for every panel and for ugg too. Costs: 24-bit `r8g8b8` (RobustUI needs that format), one buffer
   (no page flip: LVGL direct mode already draws in place), no panel off (blanking = backlight 0). The fork's
   framebuffer node uses lk2nd's address (0x90001000): RobustBoot's must point at 0x83000000, the stock one.
2. **DRM panel driver** (later): the right driver needs the panel's compatible in the tree, which lk2nd normally
   fills in. RobustBoot starts first (no lk2nd: docs/design/BOOT-FLOW.md), so a small kernel patch would map the stock
   `mdss_mdp.panel=` name to the compatible before the DSI host probes. Gives page flips, panel off, true blanking.

## Starting systems
- **Restart path** (RobustBoot writes the chosen system's image and restarts): independent of RobustBoot's kernel.
  Works as today.
- **kexec "Start it now"** into an Android 4.19 kernel: the 4.19 kernel expects the hardware as the bootloader leaves
  it (continuous splash on, Wi-Fi/modem processors off). Mainline will have changed both (DRM or simplefb clocks,
  remoteproc started Pronto). Expect a black screen or a hang until tested; plan to stop the remoteprocs and leave
  the display untouched before kexec, and fall back to the restart path.
- Starting another mainline system (postmarketOS) by kexec should be the easy case.

## Size and the bootloader's limits
A RobustBoot-only mainline config (no audio, camera, GPU, modem, Venus) should be no larger than today's 4.19
(15.5 MiB `Image.gz-dtb` with 7 appended device trees). Ramdisk unchanged (24 MiB unpacked, ends 0x81b5f513 of
`RAMDISK_END_MAX` 0x83400000). Note the splash region at 0x83000000: with simplefb the kernel must keep it reserved.

## Plan (each step a `fastboot boot` RAM test; 4.19 0.3.1 stays in recovery)
1. Kernel: fork [msm89x7-mainline/linux](https://github.com/msm89x7-mainline/linux) (the user forks on GitHub, as
   with kernel_msm-4.19), branch `robustboot-mainline` from `msm89x7/7.1.3`; `families/xiaomi/mi8937/kernel-mainline/`
   with a config fragment (devtmpfs, configfs/FunctionFS, dm, loop, ext4/f2fs/vfat/exfat/erofs, kexec, ramoops,
   simplefb, HID) and the two dts patches (stock splash address, pmic-id). Build in the same Docker setup.
2. Blind start: RAM boot with the 0.3.1 ramdisk. Success = adb over USB. Failure: restart into 4.19 recovery and read
   /sys/fs/pstore. No serial console on santoni, so pstore is the only log.
3. Profile: `KERNEL_FLAVOR=mainline` values for touch, keys, brightness, pixel format (a second profile set, or a
   second family `xiaomi/mi8937-mainline`, chosen when building). RobustUI: `r8g8b8` and single buffer.
4. Wi-Fi with wcn36xx, battery with smbchg/fg, USB host.
5. kexec to Android 4.19 and to postmarketOS; then decide whether a mainline build ships, and for what.
6. Later: DRM panel by the stock command line; upstreaming santoni's dts with the msm89x7 maintainers.

Sources: [upstream qcom dts](https://github.com/torvalds/linux/tree/master/arch/arm64/boot/dts/qcom),
[MSM8937 series v10](https://www.mail-archive.com/freedreno@lists.freedesktop.org/msg40665.html),
[postmarketOS santoni](https://wiki.postmarketos.org/wiki/Xiaomi_RedMi4x_(xiaomi-santoni)),
[pmaports msm89x7 MR](https://gitlab.com/postmarketOS/pmaports/-/merge_requests/5603).
