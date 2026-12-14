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
