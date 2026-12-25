# Backup format

A backup is a copy of partitions, not of an operating system: raw contents, whatever is in them. It is not mounted, not
decrypted and not interpreted. There are two kinds.

| | On the phone (Backup & Restore) | From a computer (`tools/host/rb-backup.sh`, over adb) |
|---|---|---|
| For | the partitions chosen | every partition, before the first install; userdata only with `--include-userdata` |
| Files | `<partition>.img.gz`, past 4 GB going on in `.img.gz.1`, `.2` ... | `<partition>.img`, not compressed |
| Lists | `SHA256SUMS` (of the files), `IMAGES` (sha256, size, partition: of the raw contents) | `SHA256SUMS`, `MISMATCH.txt` (empty when all is right), `backup.log` |
| Beside them | `LOCK` when the data's screen lock belongs to a security chip | `gpt-primary.bin`, `gpt-backup.bin`, `meta/` (table, properties, kernel command line) |

Backups made up to 0.5.8 on the phone hold `.img` and no `IMAGES`. Both kinds are restored by RobustBoot.

## Making one
- A mounted file system is held still while it is read, so that the copy is of one moment.
- Every file is read back from the storage and compared. A backup that was stopped or failed is removed: a part must not pass for
  a whole.
- `userdata` brings `oem` along: the key it is encrypted with. One without the other can never be read again.

## Restoring
1. Every file is checked against its sha256, and every size against its partition, **before anything is written**.
2. Written, read back, compared.
3. `protected` partitions (bootloader, TrustZone) are never written.
4. `identity` partitions (IMEI, calibration, keys) are restored only when chosen by name. Use this phone's own backup only:
   RobustBoot does not check which phone a backup came from.

## Privacy
A backup holds what is unique to the phone and to its owner: IMEI, addresses, serial number, keys, files. Never commit or upload one.
