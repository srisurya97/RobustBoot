# RobustBoot backup format (RBF v1)

**Principle:** a backup is a copy of the *eMMC partitions*, not of any operating system.
It doesn't depend on, and never interprets, what is stored inside a partition: Android, Sailfish,
a recovery, encrypted or plain, f2fs, ext4, erofs, logical super partitions, or garbage. The same
backup restores the device to the same state, whatever was installed before or after.

## Rules
1. **Raw block images only.** One file per GPT partition, `dd`-exact, full partition size.
   - No filesystem-level (file-by-file) archives and no `.win` archives.
   - No mounting, no decryption, no knowledge of Android's dynamic partitions (`system` and
     `cust` are saved as the physical partitions they are).
2. **Identified by GPT name, checked by geometry.** Every image is tied to the GPT entry it came from
   (name, number, start sector, length). Restore refuses to write if the target GPT entry differs.
3. **Integrity first.**
   - Every image has a sha256 computed **on the device** before and after it is read, and again
     on the copy. A backup with any mismatch is marked incomplete.
   - Restore checks the hash before writing and reads the partition back afterwards to confirm it.
4. **Partition table included.** Raw primary GPT (LBA 0–33) and backup GPT (last 33 sectors) are
   saved, so even the table itself can be restored or compared.
5. **Same format everywhere.** Backups created on the host (`tools/host/rb-backup.sh` over adb) and
   on the device (RobustBoot → SD card) are identical and interchangeable.
6. **Compression is transport only.** An image may be stored as `.img.zst`, but the hash always refers
   to the uncompressed raw bytes.

## Layout
```
<backup-dir>/
  <partname>.img        raw image, one per GPT partition (userdata only if requested)
  gpt-primary.bin       LBA 0..33 of mmcblk0
  gpt-backup.bin        last 33 sectors of mmcblk0
  SHA256SUMS            sha256 of every verified image (raw bytes)
  MISMATCH.txt          empty if every image was verified
  backup.log            what happened, with timings
  meta/
    gpt-table.txt       mmcblkNpX name start=… sectors=…   (the geometry used by restore)
    disk_sectors.txt
    getprop.txt cmdline.txt kernel.config mounts.txt lpdump.txt   (informational only, never used by restore)
```

## Restore rules (robustboot restore, to be implemented)
- Choose partitions by name, or use the default group (see below).
- Check: geometry matches `meta/gpt-table.txt`, image size equals the partition size, and the sha256 matches.
- The **protected** group (`sbl1*`, `rpm*`, `tz*`, `devcfg*`, `aboot*`, `cmnlib*`, `keymaster*`,
  `lksecapp*`, `DDR`, `sec`, `ssd`, `apdp`, `msadp`, `dpo`, `dip`, `mdtp`, `limits`, `syscfg`, `mota`)
  needs an explicit `--allow-protected` flag and a typed confirmation.
- The **identity** group (`modemst1`, `modemst2`, `fsg`, `fsc`, `persist`, `oem`, `devinfo`) also needs
  confirmation, because it is device-unique data.
- After writing: read back, compare the hash, and `sync`.
- Partitions that belong together are restored together, with a warning if only part is chosen:
  - `system` + `cust` (super)
  - `oem` + `userdata` (the encryption key and the data it unlocks)

## Note on privacy
Backups contain device-unique secrets (IMEI/EFS, MACs, serial number, /data key material). They are
never committed to git or uploaded to the build repository.
