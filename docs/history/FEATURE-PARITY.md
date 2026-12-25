# Feature parity with other recoveries (history)

> Written while RobustBoot ran on a TWRP base (up to 0.2.1). Since 0.3.0 there is no TWRP in RobustBoot; this list
> stays as the checklist of what users of TWRP expect.

Source of truth: the UI definition of our own TWRP build (twrp-12.1, CI build 2, `twres/portrait.xml` from the
recovery.img ramdisk: 82 pages, every button and `tw_action`). Each TWRP feature is listed with where it lives in
RobustBoot and its state. Re-check against the next TWRP build: extract `twres/portrait.xml` and compare the
page/action lists (`<page name=`, `{@...=Label}`, `tw_action=`).

State: **live** = works with real data on the phone today · **screen** = the screen exists, the action waits for
rbd · **planned** = in docs/history/PLAN.md · **n/a** = does not apply, with the reason.

## Install
| TWRP | RobustBoot | State |
|---|---|---|
| Install Zip (pick from storage) | Partitions & filesystem → Browse → tap a .zip → Install | live browse, screen install |
| Zip queue (Add more Zips, Clear Zip Queue) | Install → Queue: Add zip, Clear | screen |
| Zip signature verification | Install options; Settings → Install | screen |
| Reboot after installation | Install options; Settings | screen |
| Automatically reflash TWRP after a ROM / Inject TWRP after install | Automatic: RobustBoot lives in boot and in recovery; starting a system writes neither. While RobustBoot is only in recovery, an install that writes recovery puts it back | screen |
| Unmount System before installing a ZIP | Settings → Install | screen |
| Skip digest check before installing zip | not offered: zips are always checked | by design |
| Wipe Cache/Dalvik after flashing | Install options "Wipe caches afterwards" | screen |
| Install Image (flash .img to a partition) | Files → tap an .img → Flash to a partition (size check, name guess) | live choice, screen flash |
| Flash to both slots | shown on A/B devices only (`slot` from rbd, BOOT_AB in the profile) | planned |
| ADB Sideload (+ wipe cache/dalvik) | ADB → Sideload | screen |
| Install TWRP App / Uninstall TWRP App | — | n/a: no companion app |

## Wipe
| TWRP | RobustBoot | State |
|---|---|---|
| Swipe to Factory Reset | Wipe → Factory reset (what is erased and kept, latest snapshot shown, slide) | screen |
| Wipe Cache / Dalvik | Wipe → Caches | screen |
| Format Data | Wipe → Format data → Format (f2fs/ext4) | screen |
| Wipe Encryption | same as Format data (removes encryption) | screen |
| Advanced Wipe (pick partitions) | Partitions tab → a partition → Wipe this partition | screen |
| Use rm -rf instead of formatting | not offered: formatting with the 4.19 profiles is the safe path | by design |

## Backup / Restore
| TWRP | RobustBoot | State |
|---|---|---|
| Backup (choose partitions, storage, name, append date) | Backup & Restore → Backup (snapshot named by date) + Advanced | screen |
| Select Storage (internal, SD, USB OTG) | Save to: SD card, Internal, Computer | screen |
| Enable compression | Settings → Backup → Compress snapshots | screen |
| Backup encryption (password) | Settings → Backup → Encrypt snapshots | screen |
| Skip digest generation / Enable digest verification | not offered: sha256 always written and checked | by design |
| Disable free space check | Settings → Check free space first | screen |
| Refresh sizes | sizes are read live | — |
| Restore (select backup, partitions) | Restore → snapshot list → snapshot → Restore selected | screen |
| Delete Backup / Rename Backup | Snapshot → Rename, Delete | screen |
| Restore keymaster/decrypt warnings | restore checks (same phone, images intact, geometry, read-back) | screen |
| Change TWRP folder | Settings → Backup → Folder | screen |
| Slot A / Slot B | A/B devices only | planned |

## Mount / storage / partitions
| TWRP | RobustBoot | State |
|---|---|---|
| Mount / unmount partitions | Partitions tab → a partition → Mount/Unmount (shows device, fs from the superblock, mount point) | live info, screen action |
| Mount system read-only (system_readonly prompt) | partition sheet for system/vendor: "Mount read-only" (default on) | screen |
| Decrypt Data (PIN / pattern / password) | Storage → Internal storage → Unlock | screen (rb-decrypt planned) |
| Decrypt Users (multi-user FBE) | Unlock → Other users | screen |
| Enable / Disable MTP | Storage → Show files on a computer | screen |
| Mount USB Storage (UMS) | MTP covers it; UMS would expose a mounted fs twice | by design |
| Repair / Resize / Change File System | partition sheet → Repair, Resize, Change fs | screen |
| Partition SD Card (ext partition) | Format SD card → Layout: one partition / + ext4 for Linux | screen |
| Fix Contexts | Partitions tab → Fix contexts | screen |
| Unmap Super Devices | Partitions tab → Unmap super | screen |
| Merge Snapshots (Virtual A/B) | shown on Virtual A/B devices only | planned |

## Advanced
| TWRP | RobustBoot | State |
|---|---|---|
| File Manager (browse) | Partitions & filesystem → Browse | live |
| Copy / Move / Delete / Rename file or folder, chmod, chmod 755 | file sheet: Copy, Move, Rename, chmod, Delete; path bar: + Folder | screen |
| Open Terminal Here | file sheet → Terminal | screen |
| Edit File | — | planned (text view first) |
| Terminal | Home → Terminal (keyboard, rb-tools on PATH) | screen (commands not run yet) |
| Copy Log (+ logcat, kernel log) to SD | Logs → Save to the SD card | screen; kernel log view is live |
| Flash Current TWRP / Install Recovery Ramdisk | Boot → Install RobustBoot as recovery | screen |
| Install Kernel | Boot → Replace kernel | screen |
| Fix Recovery Bootloop | Boot → stored images and the recovery copy cover it | planned |
| Reload Theme | — | n/a: one built-in UI |
| Screenshot (volume + power) | `tools/host/fbshot.py` over adb; key combo when key navigation exists | planned |
| Lock screen (swipe to unlock) | Settings → Display (screen off after) | planned |

## Reboot
| TWRP | RobustBoot | State |
|---|---|---|
| System, Recovery, Bootloader, Power Off, EDL | Reboot | screen |
| Fastboot (fastbootd) | Reboot → Fastbootd (no restart, adb stays on); `adb reboot fastboot` | simulated phone; USB not tried yet |
| Download | — | n/a: Samsung only |
| Slot A / Slot B | Reboot → Active slot (A/B devices only) | planned |

## Settings
| TWRP | RobustBoot | State |
|---|---|---|
| 24-hour clock, time zone, DST | Settings → Time and language | screen |
| Brightness, screen timeout | Settings → Display | screen |
| Vibration | Settings → Display → Vibrate on touch | screen |
| Language | Settings → Language | screen (English only for now) |
| Use SHA2 for hashing | always sha256 | by design |
| Simulate actions for theme testing | Settings → Safety → Dry run (for every action, not only themes) | screen |
| Simulate failure | — | n/a: theme testing |
| Reversed navbar layout | — | n/a: no navbar |
| Restore defaults | Settings → Restore defaults | screen |

## Modules
TWRP has no module screen (OrangeFox adds a Magisk manager). RobustBoot: Home → Modules, shown once Magisk is
installed: Magisk modules on/off, remove, install, disable all for bootloops. See docs/design/MODULES.md.

## RobustBoot only (TWRP has no equivalent)
Write guard and partition classes, snapshot manifests with sha256, critical partitions only through Advanced,
live ADB control (connected computers, disconnect/block/allow), last-boot log (pstore) view, stored boot images,
format profiles every 4.19 kernel can mount, multi-device framework.

## Wiping data
Factory reset and Advanced wipe's "data" remove everything in /data except `media` (the user's files) and what leads to
the key those files are encrypted with (`WIPE_KEEP` in rb-do.sh): vold's keys, LockSettings, the synthetic password and
keystore. So Android's screen lock stays. It refuses, before removing anything, when one of these is missing or when
Android has more than one user. Advanced wipe's "internal storage" removes everything in
/data (files, apps, settings), with a new encryption key; it also works when /data does not open.

## Not planned: A/B and Virtual A/B
Every phone RobustBoot supports is A-only with dynamic partitions (owner's decision, 2026-12-22). A ROM zip with only a
payload.bin is refused with that reason.

## TWRP's command lines (twrp-12.1, `partition.cpp` / `partitionmanager.cpp`; history: the TWRP base up to 0.2.1)
These exact invocations are tested against rb-tools (test section 5) before TWRP's names are linked to them.

| TWRP action | Command | Note |
|---|---|---|
| Format ext4 | `mke2fs -t ext4 -b 4096 -I 512 [-O metadata_csum,64bit,extent] DEV BLOCKS` (+ `e2fsdroid` for SELinux labels) | uses mke2fs defaults, so the 4.19 profile (`MKE2FS_CONFIG`) is required |
| Repair ext4 | `/system/bin/e2fsck -fp DEV` | |
| Resize ext4 | `/system/bin/resize2fs DEV [SIZE]` | |
| Format f2fs | `/system/bin/make_f2fs -g android -O project_quota,extra_attr [-O casefold -C utf8] DEV BLOCKS` (+ `sload_f2fs`) | Android's name for mkfs.f2fs; casefold only if `external_storage.casefold.enabled`. The ROM kernel has `CONFIG_UNICODE=y` |
| Repair f2fs | `/system/bin/fsck.f2fs -a DEV` | |
| FAT | `mkfs.fat DEV`, `/system/bin/fsck.fat -y DEV` | |
| exFAT | `mkexfatfs DEV`, `/system/bin/fsck.exfat DEV` | `mkexfatfs` is the old exfat-fuse name, so link it to `mkfs.exfat`. exfatprogs' fsck without options may prompt; TWRP has no tty (hang risk, tested with `</dev/null` and a timeout) |
| SD partitioning | `sgdisk --zap-all`, `sgdisk --new=…`, `sgdisk --gpttombr` | tested on a loop image only |
