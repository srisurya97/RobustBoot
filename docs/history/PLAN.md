> History: the plan since 2026-12-13, kept as written. What is true today is in docs/README.md's other folders.

# RobustBoot: enhanced recovery for Redmi 4X (santoni), part of redmi4x-newlife

The enhanced recovery is called **RobustBoot**.

Written 2026-12-13. Everything marked ✅ was checked on the phone or in the source repos. Everything marked ❓ still needs to be checked.

---

## 0. Ground truth (the phone as it is today)

| Item | Value |
|---|---|
| Device | Redmi 4X `santoni`, 3 GB RAM, 32 GB eMMC, panel `ili9881c_ebbgDJN_720p` ✅ |
| ROM | LineageOS 22.2 UNOFFICIAL `lineage_Mi8937_4_19` (0xCAFEBABE, 2025-03-29) ✅ |
| Kernel | 4.19.325-Mi8937v2 at commit `e21abb839f27` (public: Mi-Thorium/kernel_msm-4.19, `mithorium/a13/master`) ✅ |
| Bootloader | LK `aboot`, unlocked, `orange`; no vbmeta, no dtbo ✅ |
| Boot images | header v0, `Image.gz-dtb` with 7 appended DTBs, page size 2048 ✅ |
| Super | retrofit: `system` (p24, 3 GiB, holds the lp metadata) + `cust` (p48, 512 MiB). `system_ext` spans both. About 99% full ✅ |
| /data | f2fs, FBE v2 and metadata encryption (`dm-default-key`), key in `oem` → `/metadata` ✅ |
| Recovery | Mi-Thorium TWRP 3.7.1_12-0 `twrp_mi8937_4_19` (2024-05-20, kernel 4.19.312), sha256 `20dc5b94…2f685` ✅ |
| boot.img | sha256 `db6b1b78…4abad` ✅ |
| pstore | ramoops works: `console-ramoops-0` and `pmsg-ramoops-0` ✅ |

## 1. Strategy

```
Phase A: develop      Power-on    → BOOT     → RobustBoot (being developed)
                      Vol-Up      → RECOVERY → TWRP 3.7.1 (untouched)
                      Vol-Down    → fastboot (untouched)
Phase B: promote      RobustBoot → RECOVERY partition; BOOT gets back LineageOS (or hybris-boot later)
                      The TWRP image stays in the backup as the last-resort image
```

Rules:
1. **Never write** to `sbl1*`, `rpm*`, `tz*`, `devcfg*`, `aboot*`, `cmnlib*`, `keymaster*`, `lksecapp*`, `DDR`, `sec`, `ssd`, `apdp`, `msadp`, `dpo`, `dip`, `mdtp`, `limits`, `syscfg`, `mota`.
2. **Never wipe** `modemst1/2`, `fsg`, `fsc`, `persist`, `oem`, `devinfo` (restore them only from our own backup).
3. Every new image is first started with **`fastboot boot` (RAM only)**. It's flashed only after it works.
   - santoni's LK supports `fastboot boot`: there's a community report of "Booting OKAY" ✅. We still need to confirm it on this phone ❓.
4. Keep these known-good images at hand at all times: original `boot.img`, TWRP `recovery.img`, and the LineageOS 22.2 recovery.

## 2. Milestones

### M0 Safety net (no writes to the phone)
- [x] Connect USB. Back up every partition except `userdata` to `~/redmi4x-newlife/backup/<date>/`, with a sha256 manifest and a check against sha256 computed on the phone.
  - Done 2026-12-13 with `tools/host/rb-backup.sh`: 48/48 partitions, 0 mismatches, 4.2 GB → `~/redmi4x-newlife/backup/2026-12-13-live/`
- [x] Also save the GPT (raw primary and backup copies), `lpdump`, the `getprop` output, `/proc/config.gz` and the cmdline.
- [x] Copy the backup to a second place: phone SD card `/sdcard1/RobustBoot-backup/2026-12-13-live/` (50/50 files sha256-verified on the device, 2026-12-13). userdata is deliberately not backed up (a fresh Android setup is acceptable).
- [x] Reboot to fastboot. Run `fastboot getvar all` and save the output. Test `fastboot boot <TWRP recovery.img>`, which writes nothing.
  - Done 2026-12-13: LK 0.5, `product:santoni`, `max-download-size` 0x1ff00000 (512 MiB). `fastboot boot` **works**: TWRP started from RAM, and recovery and boot were byte-identical afterwards.
  - ⚠ `oem device-info`: **Device critical unlocked: true**, so fastboot *can* write `aboot`/`sbl1`/`tz` and so on. Host-side flash helpers must guard them too, not only RobustBoot.
  - ⚠ For a `fastboot boot`, LK **appends `androidboot.mode=charger`** after the image's own `androidboot.mode=recovery`. RobustBoot's charger-mode detection (M2) must **not** trust `androidboot.mode` alone. Use the power-on reason or an explicit flag instead.
- [ ] Research EDL as the last resort: the santoni test-point photo, and the firehose programmer from the MIUI 11 fastboot ROM (check `8937` vs `8940`, and whether authorization is needed). Store them in the backup folder. ❓

### M1 Reproducible builds
- [ ] **Kernel:** sync Mi-Thorium `kernel_manifest` branch `mithorium-4.19`. It contains:
  - kernel_msm-4.19 `mithorium/a13/master`
  - the devicetree repos
  - the techpacks (audio, camera)
  - the prima Wi-Fi driver
- [x] Rebuild the exact ROM kernel at `e21abb839f27`. Compare the result's config with `/proc/config.gz`.
  - Done 2026-12-13 in Docker on the Mac (`tools/kernel/`, Debian clang 19.1.7 + LLD): `4.19.325-Mi8937v2-ge21abb839f27`, 7 appended DTBs, **config identical to the phone's (0 differences)**.
  - Lessons: (1) the ROM also uses `vendor/feature/erofs.config`, which isn't in the public BoardConfig; /vendor and /odm are erofs. (2) The manifest's `drivers` linkfile is needed: techpack symlinks resolve through `$SRC/drivers`. (3) The sdm439 techpack and dts are needed even for santoni.
- [~] Recovery kernel = the same source plus a `robustboot.config` fragment (`tools/kernel/run.sh xiaomi/santoni build robustboot`: recovery recipe without `no-wlan-driver`, plus erofs):
  - `PRONTO_WLAN=y` (the current TWRP kernel lacks it ✅)
  - pstore kept
  - USB `NCM`/`RNDIS` kept
  - optional: `KEXEC` (experimental), `DEVTMPFS`
  - `MODULE_SIG_FORCE=y` is set, so everything is built in, no modules.
- [ ] **Recovery userspace:** twrp-12.1 minimal manifest plus these trees:
  - Mi-Thorium `twrp_device_xiaomi_mi8937` (`k4.19/android-12.1`)
  - Mi-Thorium `twrp_device_xiaomi_mithorium-common`
  - our own kernel instead of the prebuilt
- [ ] Build host: **GitHub Actions** (ubuntu runner, a free-disk-space step first, about 25 to 29 GB free by default). The kernel alone can also be built **locally in an arm64 Linux Docker container** on the Mac, for fast iteration.
- [ ] First goal: build stock TWRP from source and check that it matches the behaviour of the installed image. Only then add features.

### M1b Newer components (user request 2026-12-13)
- [ ] **TWRP core = latest official TeamWin twrp-12.1** (21 newer core commits than the installed 2024-05 build: metadata_csum wipe, f2fs repair fix, exFAT 1.3, symlink fix, full partition tools). In progress: `.github/workflows/build-twrp.yml`.
- [ ] **Newest Mi-Thorium 4.19 kernel** for RobustBoot (`PIN_DATE=HEAD`, branch heads of Oct 2026) after the pinned baseline works. (2026-12-19: mainline now has display, Pronto Wi-Fi and the charger for santoni in msm89x7-mainline; QSEECOM, needed for /data decryption, still only in 4.19: docs/kernel/MAINLINE.md.)
- [ ] **rb-tools**: newer static userspace tools (e2fsprogs, f2fs-tools, util-linux/sgdisk, busybox, dropbear, wpa_supplicant), built separately.
  - ⚠ Format with **4.19-compatible features only**. New mkfs defaults (e.g. ext4 `orphan_file` in e2fsprogs ≥1.47, new f2fs features) make filesystems that the 4.19 kernel *can't mount*. Use new tools freely for fsck/repair and inspection; restrict their mkfs feature flags.

### M2 RobustBoot v0.1: start-up and identity
- [ ] Rename: `ro.robustboot.version`, splash and title screen. Keep the TWRP credits and license.
- [~] Boot test from RAM (`fastboot boot`). Check: display, touch, USB adb, decryption of /data, mounting super.
  - 2026-12-14: the RobustBoot kernel (with TWRP's ramdisk, `tools/host/bootimg.py swap-kernel`) boots: display,
    touch, USB adb ✅. /data decryption and super: not yet checked.
- [ ] Charger mode: if started with `androidboot.mode=charger` (from the `boot` partition), show charging and nothing else.

### M3 Safety features
- [ ] **Firmware write guard:** the partitions in rule 1 are made read-only at start-up (`blockdev --setro`), and TWRP's flash list refuses them. An override needs a typed confirmation.
- [ ] **`robustboot backup` / `robustboot restore`:** **OS-agnostic** raw block images per GPT partition, in the **RBF v1** format (docs/design/BACKUP-FORMAT.md). No filesystem or OS knowledge: works the same whether the phone runs LineageOS, Sailfish or nothing. Checks the geometry and sha256 before writing, reads back afterwards, guards the protected and identity groups. The same format is produced on the host (`rb-backup.sh`) and on the device (to the SD card).
- [ ] **pstore keeper:** at every start, copy `/sys/fs/pstore/*` into `/cache/robustboot/pstore/<timestamp>/`, and show the last one in the UI and over adb.
- [ ] **Boot-image store:** `/cache/robustboot/images/` (or the SD card) holds named `boot.img`s (lineage, hybris-test, ...). "Install to BOOT and reboot", with a hash check.

### M4 Remote access
- [x] 2026-12-14 **ADB screen** (core/rb-ui/src/adb.c, moves into rbd): USB adb is the default and always on
  (rb-ui switches `sys.usb.config` back to adb if something turned it off; no switch for it in the UI). Wireless
  is off until switched on (`service.adb.tcp.port`, adbd restart). Live list of connected computers from adbd's
  sockets in /proc. Disconnect = SOCK_DESTROY of that connection + an iptables REJECT rule (chain `rb_adb`) so the
  redial is refused; Allow removes the rule. Verified on santoni over an `adb forward` (localhost blocks cover
  127.0.0.1 and ::1). Not yet tested over real Wi-Fi (no wlan0 in the TWRP build).
- [x] 2026-12-14 UI round 2: Home shows snapshot count (one snapshot = one complete backup); Restore lists
  snapshots and a snapshot shows its own partitions; ordinary partitions only on the normal screens. Critical
  (identity) and do-not-touch (protected) partitions only through Advanced: backup ticks them, restore leaves
  identity unticked and keeps protected locked by the write guard. Destinations: SD card, internal storage,
  computer. "Boot images" became "Boot". ADB: the USB cable is listed with the other connected computers.
- [x] 2026-12-14 **File manager** under "Partitions & filesystem" (core/rb-ui/src/storage.c): Storage tab with
  internal / SD / USB from the profile's STORAGE_* mount points, live mount state and free space (statvfs);
  Browse (folders first, sizes, Up); a file's sheet: .zip -> Install, .img -> Flash to a partition (ordinary
  partitions only, too-small ones greyed, target guessed from the name), Copy/Move/Delete; Format with a
  filesystem choice (exFAT/FAT32/ext4/f2fs for SD, f2fs/ext4 for internal) and a slide. Partitions tab lists
  all partitions with their class. Browsing is real on the phone (SD card); install/flash/format/copy/move/
  delete are screens only until rbd does them.
- [x] 2026-12-14 **TWRP parity** (docs/history/FEATURE-PARITY.md, from our TWRP build's own portrait.xml): new screens Wipe
  (factory reset, caches, format data), Install (queue + options), Sideload, Unlock data (PIN, other users),
  partition sheet (live device/fs/mount probe; mount, repair, resize, change fs, back up, flash, wipe), Boot
  (stored images, replace kernel, install RobustBoot as recovery), Logs (live kernel log, save to SD), Terminal,
  Settings; MTP switch; SD layout; Fix contexts / Unmap super; fastbootd and A/B slot in Reboot; snapshot
  rename/delete; file rename/chmod/terminal here/new folder.
- [x] 2026-12-14 **Home reorganised + Modules** (docs/design/MODULES.md): Home = Backup & Restore, then Install / Wipe /
  Partitions & filesystem / Modules / Boot / ADB, then a tools strip (Logs, Terminal, Settings, Reboot). Install
  is a screen again (storages, sideload). Modules (only once Magisk is installed): Magisk
  status from boot's ramdisk, modules from /data/adb/modules (module.prop + disable/remove/update flags),
  disable-all. Status bar battery read live on the phone. (A RobustBoot add-on system was tried and dropped:
  not needed.)
- [ ] rbd: Magisk flag files (on/off, remove, disable all); live Magisk check of the boot partition.
- [ ] Terminal: run commands (pty) and show output; file text view/edit.
- [ ] rbd: zip install (update-binary, signature shown first), flash with size check + read-back, format with
  the 4.19 profiles (docs/workflow/RB-TOOLS.md), copy/move/delete. Flashing `system`/`cust` must go through super
  (lp metadata), not raw. needs /data unlocked (rb-decrypt) on an encrypted LineageOS /data.
- [ ] Snapshot model from rbd: scan SD card, /data/media and the computer for RBF manifests (preview uses demo rows).
- [ ] A computer with IPv4 and IPv6 on the same Wi-Fi can come back on the other address: block by MAC
  (`-m mac --mac-source`, needs CONFIG_NETFILTER_XT_MATCH_MAC) once Wi-Fi works and it can be tested.
- [ ] rb-ui must be started by init as its own service: started from `adb shell` it sits in adbd's cgroup, and
  init kills that cgroup when adbd restarts (wireless on/off).
- [ ] **adb authentication:** build with `ro.adb.secure=1` and put the Mac's adb public key in `/adb_keys` in the ramdisk. Over USB, allow a fallback if the key is missing (a "trust USB" setting).
- [ ] **Wireless adb.** Start-up sequence (from the ROM's init files ✅):
  1. mount `modem` (vfat) → firmware `wcnss.mdt/.bNN` (`/vendor/firmware_mnt/image`)
  2. firmware search path: `/vendor/firmware/wlan/prima/` needs `WCNSS_qcom_cfg.ini`, `WCNSS_cfg.dat`, and `WCNSS_qcom_wlan_nv.bin` + `WCNSS_wlan_dictionary.dat` (from `persist`)
  3. run `wcnss_service` (vendor binary, loads the calibration into `/dev/wcnss_wlan`)
  4. `echo sta > /sys/module/wlan/parameters/fwpath` → `wlan0` appears
  5. `wpa_supplicant` (vendor binary or a static build) with `/cache/robustboot/wifi.conf`
  6. DHCP (static busybox `udhcpc`)
  7. `adbd` on TCP port 5555, **authentication required**
  - Note: `persist/wlan_mac.bin` is missing (a broken symlink), so the MAC comes from wcnss_service/NV. Check this ❓
- [ ] **USB networking + ssh:** NCM/RNDIS gadget plus dropbear (static) with the Mac's key only. This is the second way in.

### M5 Porting helpers
- [ ] Data modes: "LineageOS" (f2fs, encryption) ↔ "Sailfish" (ext4, no encryption), with a backup prompt first.
- [ ] Super tools: `lpdump`, `lpmake`, `lpadd`, `lpflash`. Flash logical partitions with a size check (super is about 99% full).
- [ ] Log export: `robustboot logs` collects dmesg, pstore, the recovery log and getprop into one tarball.

### M6 Promote
- [ ] One week of daily use from `boot` with no problems → flash RobustBoot to `recovery` (from fastboot).
- [ ] Restore the original `boot.img` → LineageOS starts again.
- [ ] Update the backup. Write the README and the release notes.

### Later / experimental
- [x] 2026-12-14 **kexec works on santoni** (docs/design/BOOT-MENU.md): RobustBoot kernel → LineageOS kernel, Android
  fully up (boot_completed, modem, Wi-Fi, display). Needed a kernel patch (devices/xiaomi/santoni/kernel/patches)
  and `kexec` in rb-tools (2.0.32).
- [x] 2026-12-14 Boot menu screens: power-up menu (countdown, touch to wait, remember choice), starting screen,
  Boot screen (running now + where from, systems, power-up settings). Home's Boot tile shows systems + default.
- [x] 2026-12-14 Install asks "Install to": update a system in the menu, or a new system; for a new system, where it
  lives (new internal partition from the end of userdata — default, chosen by the user — or an SD ext4 partition),
  with size 4–16 GiB and the real cost of each (live SD numbers, userdata before/after).
- [x] 2026-12-14 Screens: "RobustBoot is not in boot yet" (Home, Boot) → Install to boot (what happens, checks,
  updates); Uninstall from boot (choose the system to put back). Model key boot_holds.
- [x] 2026-12-14 Boot items, generic: New boot item (typed name, partition picker with a live disk map of the
  eMMC / SD / USB, format / resize / unallocated space / as is, per-item loss warnings); Install lists boot items.
  Install to boot describes the features. Replaces the fixed "eMMC or SD" choice.
- [x] 2026-12-14 Critical/do-not-touch partitions hidden everywhere outside Backup & Restore > Advanced (rb_hidden);
  multi-boot gate with the install request and reassurance; Partitions and systems; install checkpoints (size read
  from the zip on the phone, partition, resize, snapshot, acknowledgement); lock screen (PIN, timeout) in Settings.
- [x] 2026-12-14 Boot item partition plan: kind (Android/Linux), several partitions each linked to a role
  (system/userdata/cache/metadata, root/home/swap, other), new ones in free space or room from shrinking one
  partition, existing ones formatted or as is, leftover stays free; map shows the plan; checkpoints per role.
  Same-screen redraws keep the scroll position. Tested on the phone up to two new partitions; still to check:
  using an existing partition for a role, Remove, Linux kind, the review with several partitions; page not updated.
- [x] 2026-12-14 Zip suggests a partition plan; shrink with files kept (f2fs via the kernel's resize after
  unlocking metadata encryption; ext4 unencrypted via resize2fs). Tested on the phone: suggestion, keep/erase,
  Linux kind, existing partition for a role, remove, install check. Page updated.
- [ ] rbd: unlock metadata encryption (rb-decrypt), then F2FS_IOC_RESIZE_FS shrink + GPT entry shrink; test first on
  a scratch f2fs image / the SD card, never on userdata until proven
- [x] 2026-12-14 Plan starts from the zip (its partitions, each with Edit). RobustBoot recovery image
  (make-recovery.sh: TWRP + rb-ui service, TWRP as fallback) tested with fastboot boot, then flashed to recovery on
  santoni. See docs/design/RECOVERY-IMAGE.md.
- [ ] rb-ui model built live by rbd (today the image carries a snapshot from the backup)
- [ ] rbd: lock PIN hash storage; 30 s wait after 5 wrong PINs.
- [ ] rbd: boot items (entry.prop + bootuses from the system's fstab), prepare the partition (sgdisk, mkfs) after a
  partition-table snapshot; rename and delete items.
- [ ] rbd: install/uninstall RobustBoot in boot (save + verify, write + read back, roll back); kexec cmdline =
  header cmdline + LK-appended params; trying marker.
- [ ] rbd: install with boot redirected to a file; userdata shrink + new partition (GPT end only, after a
  snapshot); SD split with copy off/back.
- [ ] rbd: boot entries on SD/cache (entry.prop, sha256), menu.prop, kexec start, "trying" marker for crash
  fallback, charger mode, Volume Up/Down at power-up; "Add a system" from a boot.img.
- twrp-14.1 base (no MSM8937 tree exists yet)
- Then: the Sailfish port (hybris-22.2), using RobustBoot as the safety net

## 3. Open questions
1. ~~Final name~~ → **RobustBoot** (decided 2026-12-13)
2. Where the backup lives: in `~/redmi4x-newlife/backup` plus a second copy where?
3. A GitHub account or repo for the build workflow: public or private? (Public runners give more free minutes.)
4. Is an SD card in the phone? (`/mnt/media_rw/1FF5-0902` is mounted, so it looks like yes ✅.) RobustBoot backups could go there.

## 4. Sources
- Mi-Thorium kernel manifest: https://github.com/Mi-Thorium/kernel_manifest (branch `mithorium-4.19`)
- Mi-Thorium TWRP trees: https://github.com/Mi-Thorium/twrp_device_xiaomi_mi8937 , https://github.com/Mi-Thorium/twrp_device_xiaomi_mithorium-common
- TWRP minimal manifest: https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp (twrp-12.1, twrp-14.1)
- AOSP adb key handling: https://android.googlesource.com/platform/packages/modules/adb/+/fdbd8a5f/docs/dev/keystore.md
- AOSP recovery README (ro.adb.secure in recovery): https://android.googlesource.com/platform/bootable/recovery/+show/master/README.md
- fastboot boot on santoni: https://forums.ubports.com/post/29765
- GitHub Actions disk space: https://github.com/easimon/maximize-build-space (forks: https://github.com/whtsky/maximize-build-space)
- santoni test point: https://c.mi.com/thread-307282-1-0.html , https://xiaomiui.net/testpoints-of-all-xiaomi-phones-7292/
- MIUI santoni fastboot ROMs: https://xmfirmwareupdater.com/miui/santoni/stable/V11.0.2.0.NAMMIXM

## Framework (multi-device)
- [x] 2026-12-13: device profiles (`devices/<vendor>/<codename>/`), generic tools read them; `tools/check-devices.sh`
  + CI keep generic code free of device facts. Refactor verified: santoni's ROM and RobustBoot kernel `.config`s
  are identical before and after. See docs/workflow/PORTING.md.

## Own UI and layered build (decided 2026-12-13, docs/design/ARCHITECTURE.md)
- [x] TWRP CI build 2 succeeded and RAM-boots on santoni (adb, display, touch OK) (recovery.img 34 MB, 1 h 40 min, 27,832 steps): the platform layer source
- [ ] tools/image/: extract the platform layer from recovery.img (drop TWRP GUI/resources), mkbootimg assembly
- [ ] rbd daemon + `robustboot` CLI (write guard lives here)
- [x] 2026-12-14 rb-ui runs on santoni (TWRP build 2 RAM-booted, TWRP's UI service stopped): display + touch + navigation
  work; phone framebuffer captures are byte-identical to the Mac previews. Next: rbd + real data, keys, power/blanking
- [x] 2026-12-14 UI: Backup and Restore are one screen with a Backup | Restore switch (restore: identity opt-in,
  protected never written); "Wireless ADB" became "ADB"; "Partitions" became "Partitions & filesystem"
- [ ] rb-decrypt (later)

## Own base, no TWRP (2026-12-19, version 0.3.0)
Done; tested on santoni from RAM (`fastboot boot build/robustboot-recovery/robustboot-0.3.0.img`), 2026-12-19:
- [x] busybox init (`core/init/`), devtmpfs, partition links, uevent helper; `rb-props` (bionic property area for zip
  installers' getprop), `rb-reboot` (restart with a reason); static adbd (Ubuntu + Buildroot patches, auth stub)
  over a configfs FunctionFS gadget; `tools/host/make-image.sh` builds the image from scratch (ramdisk 24 MiB
  unpacked, 0.2.1 was 86 MiB). TWRP trees, its workflow and make-recovery.sh removed
- [x] kernel: DEVTMPFS, HIDRAW, Logitech/Apple/Microsoft HID; rb-ui: USB keyboard (Tab/arrows/Enter/Esc/typing) and
  mouse (pointer, wheel scroll)
- [x] families (`families/<vendor>/<family>/`, `RB_FAMILY`): one kernel and the shared files per family; Mi8937 family
  with santoni (verified) and ugg (draft). Kernel `.config` identical before and after the move
- [x] `DEVICE_DT_COMPATIBLE` + `DEVICE_STATUS=unverified`: partition writes refused on the wrong or an unconfirmed phone
- [x] ugg: touch by a name list (FocalTech `fts_ts-mi8937`, Goodix `goodix-ts`) and a fallback to any direct-touch
  device; no WLED backlight; test image and tester note in build/ugg-test/
- [x] `tools/device/collect-facts.sh` (read-only, masks serials/IMEIs/MACs); docs/workflow/PORTING.md rewritten
- [x] ui.c split into `screens/NN-*.c` (one compile unit; previews unchanged); About in the common screen style;
  Edit (pencil) of a system: name and "Start by default" (one default, always exactly one)
- [x] docs/design/BOOT-FLOW.md (what shows from power-up), docs/design/UNLOCK.md (which /data can be unlocked, and how)
- [x] no kexec start after a /data unlock in the same boot (`/tmp/rb-keymaster-used`; start screen takes the restart path)

- [x] tested on santoni: adb over USB 5 s after start (names from the profile, adbd patch 0100); init 0.4 s; 51
  partition links, super's 5 partitions; /cache and the SD card (sdhci `add_host`); uevent listener (Android kernels
  ignore /proc/sys/kernel/hotplug: STATIC_USERMODEHELPER); touch; `reboot recovery` and `reboot bootloader`;
  zip installers' getprop (a test zip running LineageOS's own update-binary: device asserts pass, nothing written);
  `ro.bionic.arch` for GApps; Wi-Fi up in 0.1 s (the hotplug helper answers firmware requests: was a 60 s wait)
- [x] 0.3.1: one image per family (`make-image.sh xiaomi/mi8937 ...`): every member's profile in /rb/devices/,
  rb-init.sh picks by device tree; santoni picks santoni (RAM, then from recovery). Written to santoni's recovery
  2026-12-19 (read back OK); the 0.2.1 it replaced is build/robustboot-recovery/robustboot-0.2.1.img (identical)
- [x] 0.3.2: write guard the TWRP way (an allow-list): built-in Qualcomm rules + the profile; unknown partitions are
  never written; protected, identity and unknown are read-only in the kernel (blockdev --setro) for every program;
  unverified phones get ordinary writes but no table changes. santoni: classes unchanged (29/7/15), guard 60 ms at
  start, tested from RAM 2026-12-19 (not written to recovery: 0.3.1 is there for the user's test)
- [x] 0.3.3: Reboot screen: "System" starts the default system (RobustBoot in boot) or names the OS in boot, read again
  at every start (it was read once, so it kept "LineageOS 22.x" after other installs); TWRP-era "Recovery: /data
  unlocked" text and the fastbootd button (no fastbootd since TWRP) removed
- [x] 0.3.3: touch reader of its own (core/rb-ui/src/touch.c): LVGL 9.6's evdev driver reports only the last state per
  poll, so a quick tap (down and up between two polls) was lost and taps needed two or three tries (user, santoni
  0.3.2, 2026-12-19). Tested with queued fake events in the build container; not yet on the phone
- [x] test-only safety nets removed (`grep -rn "deadman\|test-diag" core tools` empty, phone's test-logs deleted)

Next (on the phone):
- [ ] boot keeps 0.2.1 for unlocking /data until the unlock module (recovery has 0.3.1 since 2026-12-19)
- [ ] Wi-Fi: scan finds 0-1 networks at -86 dBm in 0.2.1 and 0.3.x alike: santoni's Wi-Fi antenna is faulty (user,
  2026-12-19; hardware fix later). Calibration is fine (persist has WCNSS_qcom_wlan_nv.bin). 0.3.3: persist mounted
  ro,noload (the write guard keeps it read-only; a journal replay would stop the mount and the calibration), scan
  waits for wpa_supplicant's results (was a fixed 3 s). Re-test after the antenna fix, with auto-join
- [ ] HID keyboard and mouse (needs a USB OTG adapter and someone at the phone); SD and USB drives over OTG
- [~] the boot menu's two start paths from the new base: 2026-12-19, 0.3.2 as the boot copy from RAM: the power-up
  menu shows (both systems, default, countdown); kexec loads EvoX (LOAD_ONLY), the restart path copies it to a RAM
  slot and clears misc (LOAD_ONLY). Not yet: the final jump / restart, and the system putting RobustBoot back
- [ ] tools/host/tap.sh needs `sendevent`, which the new base lacks (TWRP's toolbox had it): add one to rb-tools, or
  write input_event structs to /dev/input/eventN
- [ ] misc held "bootonce-bootloader" (written by Android's init on `reboot bootloader`; santoni's LK ignores it):
  rb-launch.sh clears it at every start; maybe clear it in rb-ui-start.sh too
- [ ] splash timing (is the Mi logo kept until the splash?) and adb from Linux
- [ ] ugg: the family image (build/family/) instead of the ugg-only one; tester's results (input names, device tree, facts); then RAMDISK_END_MAX, FASTBOOT_BOOT_WORKS, keys, verified

Next (development):
- [x] **wireless adb** (0.3.4): the cause of every failed test was the loopback interface, down in RobustBoot (Android's
  init brings it up; rb-init.sh did not): adb forward and nc on the phone reach adbd through 127.0.0.1. With lo up,
  `adb connect` over the forward gives a device and a root shell (santoni, 2026-12-19). rb-init.sh now brings lo up.
  The ADB screen's switch was tested with injected taps: off stops the port, on brings it back. Over Wi-Fi itself:
  re-test after the antenna fix
- [x] 0.3.6: rb-reboot from an adb shell restarts the phone (it ended adbd and the shell, and their hangup ended it
  before the restart): its own session, SIGHUP/SIGPIPE/SIGTERM ignored. `adb shell reboot recovery` tested
- [x] ugg verified (2026-12-19, the owner's decision): the tester's partition list matches the profile (27 protected,
  7 identity, 17 other, none unknown or missing), so every operation is allowed as on santoni. Still to measure on a
  ugg under RobustBoot: fastboot boot, RAMDISK_END_MAX, display, touch, keys
- [x] 0.3.8: About showed the version and build rb-ui was compiled with (0.3.4 in the 0.3.7 image). Every screen
  now reads the image's own: ro.robustboot.version and ro.robustboot.build in /rb/prop.default (make-image.sh).
  Checked on santoni from recovery
- [x] 0.3.9 Terminal: a real terminal (rb-ui term.c): one root shell (busybox sh -i) on a pseudo-terminal, kept
  while RobustBoot runs; VT100/xterm screen (colours, cursor moves, scroll regions, alternate screen) so line
  editing, history, Tab, Ctrl-C, cd, vi, top and less work; drag to scroll back 2000 lines; key row Esc, Tab, Ctrl,
  arrows, keyboard hide/show; USB keyboards type into it. Was: one `sh -c` per command (no stdin, 30 s, no cd),
  run inside the UI loop, and the output box could not scroll (not clickable)
- [x] 0.3.9 UI stalls: the USB keyboard search opened and closed every input device each second, and each close
  waits for an RCU grace period (~0.15 s on santoni's 4.19): about 0.3 s of every second frozen. It now looks again
  only when /dev/input changes
- [ ] Status bar clock: written once at start (rb-model.sh time=) and never refreshed; and wrong anyway, the RTC
  reads 1970 (Qualcomm's RTC is read-only; Android keeps the offset in /data). Fix: refresh it every minute, and
  set the time over the network (busybox ntpd) once Wi-Fi joins
- [x] Taps without sendevent: write input_event structs straight to /dev/input/eventN (the kernel passes them to
  every reader). Send a far-away position first: the kernel drops an MT position equal or close to the last one
- [ ] **unlock module** (docs/design/UNLOCK.md): vendor keymaster/gatekeeper stack from an installed LineageOS item at run
  time; far-future patch level, upgraded keys in RAM only; metadata key + dm-default-key; DE keys; then PIN (CE) for
  Android 15. Open: one Keymaster configure per power cycle? the patch level 0.2.1's TWRP reports? checkpoint=fs
- [ ] Edit screen: preview with two systems (the not-default case); boot menu "set as default" by long press (maybe)
- [ ] remaining TWRP mentions in docs (ARCHITECTURE, RECOVERY-IMAGE, TWRP-PARITY) and comments; recovery-shell facts
  that changed (busybox sh now, no mksh)
- [x] fastbootd: its own program (core/rb-fastbootd), next to adb; USB still to be tried on a phone
- [x] 2026-12-19 GPL source: https://github.com/srisurya97/kernel_msm-4.19/tree/robustboot (pinned commit + patch +
  .config; `KERNEL_SOURCE_PUBLISHED` in family.env). Was: fork Mi-Thorium/kernel_msm-4.19 under the project's GitHub account, commit our
  patch there on a `robustboot` branch, point `KERNEL_GIT`/`KERNEL_REV` at it, and link it in release notes (kernel
  and companions as built; BusyBox and the other rb-tools sources are pinned in tools/rb-tools/versions.lock)
- [ ] a LICENSE for RobustBoot's own code (the user decides)
- [x] CONTRIBUTING.md (2026-12-19). [ ] a device-profile key reference generated from `devices/_template/device.env`, before the
  repo goes public; check no identity data or blobs in git history
- [ ] rb-do.sh (2065 lines): split by operation like ui.c, once the phone tests pass
- [ ] mainline kernel for RobustBoot: analysis and 6-step plan in docs/kernel/MAINLINE.md (base msm89x7-mainline/linux
  msm89x7/7.1.3; simplefb at the stock splash 0x83000000 first; no /data unlock on mainline). Needs a GitHub fork
  of msm89x7-mainline/linux by the user. Then a general santoni mainline port
- [ ] lk2nd as a generic "second bootloader" system type
