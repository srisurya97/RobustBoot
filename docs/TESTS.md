# Tests on the phone (santoni)

## 2026-12-14: with the LineageOS 22.2 zip

Zip: `lineage-22.2-20250329-UNOFFICIAL-0xCAFEBABE-Mi8937.zip`, 1,249,869,639 bytes, sha256 `5da9b225...` (same on the
SD card and the copy on the computer). Nothing was written to the phone's partitions or the SD card in these tests;
everything ran from RAM (`/tmp`) or on the computer.

| # | Test | Result |
|---|---|---|
| 1 | RobustBoot from the flashed recovery: Install > zip > new boot item; the zip's partitions fill the plan (system 4 GiB, userdata 4 GiB, userdata shrinks 8 GiB with files kept), Edit, install check | works |
| 2 | Signature: whole-file OTA signature (PKCS#7 in the zip comment) over all 1,249,868,030 signed bytes | valid; signer CN=0xCAFEBABE (the builder's own key, sha256 `CC:28:31:B3...`), same key as the zip's otacert and as the installed system's otacerts.zip; build fingerprint the same as the running system |
| 3 | f2fs shrink with files kept: 512 MiB f2fs in /tmp, 300 random files, every third deleted, shrunk to 320 MiB mounted (`rb-f2fs-shrink`), fsck.f2fs, file cut to 320 MiB, mounted again | all fsck checks OK; 200 of 200 files match their sha256. Not covered: encryption |
| 4 | Unpack the zip's system partitions (`tools/host/sdat2img.py`: brotli + transfer list, full-OTA commands) at the op list's sizes | vendor and odm (EROFS) byte-identical to the phone's installed partitions; system differs in 7 of 1,037 MiB and system_ext in 33 of 465 MiB (ext4 changed after install: superblock, GApps) |
| 5 | Boot item start: the zip's boot.img (identical to the boot partition, sha256 `f11a722f...`) started with kexec from RobustBoot, with the bootloader's cmdline from the backup | LineageOS 22.2 booted (sys.boot_completed) after 64 s, its own kernel; metadata-encrypted userdata unlocked and mounted. The SD card waits for the screen to be unlocked (vold: "delaying scan due to secure keyguard"), as after any restart |

What the zip's installer does (updater-script), and where RobustBoot steps in for a second system:
`update_dynamic_partitions(op list, unsparse_super_empty.img)` makes the partitions inside super, then
`block_image_update(map_partition(<p>), <p>.transfer.list, <p>.new.dat.br, ...)` writes each one, then boot.img goes
to boot. RobustBoot gives it the new boot item's own "super" instead, and keeps boot.img as a file for the menu.

Still to design and build before a real second Android: lp metadata for the new super; the second system's fstab
(its userdata and metadata partitions instead of LineageOS's, patched into its ramdisk); its kexec cmdline
(`androidboot.super_partition=<its partition>`).

## 2026-12-14: from the UI (flashed recovery)

Recovery image `robustboot-recovery-2026-12-14c.img` (sha256 `b92d0d7f...`): tested with `fastboot boot`, flashed,
read back (match), started by `adb reboot recovery`.

| Test | Result |
|---|---|
| Boot > **Start it now** (LineageOS in the boot partition, RobustBoot not in boot): rb-kexec-boot.sh reads boot, unpacks the kernel, builds the command line, kexec | the screen shows each step with its details (18 MiB kernel, 3469 KiB ramdisk, 36 MiB Image, 25 parameters); LineageOS booted in 64-67 s on its own kernel |
| The command line built for LineageOS vs a normal power-up | the same 25 parameters; only `board_vol` (battery voltage, read by LK at each boot) differs |
| Reboot > RobustBoot | restarted into recovery; rb-ui up again |
| Reboot > Bootloader | fastboot mode |
| Reboot > System | LineageOS (tested earlier today) |
| Reboot > TWRP | TWRP's own UI; stays until the next boot (tested earlier today) |
| Every screen one tap from Home, and Restore, Partitions, the SD card browser, Settings, Install to boot, Partitions and systems | render with live data; no errors |
| Not tested | Power off (needs a hand on the power key to come back); everything that writes (install, backup, restore, wipe, format, flash, partition plans) is still a demo |

Bugs found and fixed while testing:

- The bootloader changes values in the command line (`buildvariant=userdebug` became `buildvariant=user`), so the
  kexec script finds RobustBoot's own parameters by name, not by exact text.
- The booting screen's refresh timer was deleted with the screen it was made on: it now lives on its own and stops
  when the screen is left.
- Long screens scrolled their title bar (and Back) away: the bar is now pinned.
- The Boot screen had no way to start the system in boot when RobustBoot is not in boot: **Start it now** added.
- The boot menu opened from recovery counted down and would start the default system by itself: it now counts down
  only at power-up.
- tools/host/tap.sh: a repeated tap at the same point reached a freshly started rb-ui at 0,0 (the kernel drops
  repeated positions); fixed.

## 2026-12-14: install list and rotation (`robustboot-recovery-2026-12-14d.img`, sha256 `28f38e8c...`)

| Test | Result |
|---|---|
| Install with the LineageOS zip, Update LineageOS 22.2 | lists system 1.0 GiB, vendor 275 MiB, product 1.7 GiB, odm 4.1 MiB, system_ext 466 MiB (inside super), boot 21.8 MiB, all ticked; unticking vendor shows the mixed-versions warning |
| New boot item, eMMC | system 4.0 GiB + userdata 4.0 GiB; room from shrinking userdata by 8 GiB, files kept (green) |
| New boot item, SD card | system 4.0 GiB + userdata 2.0 GiB (4 does not fit); shrinking mmcblk1p1 erases its files (red) |
| Settings > Orientation > Landscape | the screen turns, every screen is laid out for 1280 x 720, taps and scrolling land where shown |
| Landscape, then reboot into recovery | comes back in landscape (`/cache/robustboot/settings.conf`) |
| Auto-rotate | santoni: no readable accelerometer in recovery (behind the ADSP); the switch says so and the chosen orientation is used. The sensor path is untested on a phone that has one |

## 2026-12-14: Boot in RAM (`robustboot-recovery-2026-12-14e.img`, sha256 `58d89220...`)

| Test | Result |
|---|---|
| Files > SD card > boot-lineage.img (LineageOS's boot.img) > Boot in RAM | "Starting in RAM ... Nothing is written"; LineageOS up in 67 s |
| Files > the LineageOS zip > Boot its kernel in RAM | boot.img unpacked into /tmp; LineageOS up in 68 s |
| Boot > Boot in RAM > Choose a file | opens Install's storage list, then Files |
| TWRP 3.7.1 image > Boot in RAM | warning shown (large ramdisk); when started anyway the phone restarts into LineageOS; see BOOT-MENU.md |
