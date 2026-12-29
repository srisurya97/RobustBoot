# To do

State: 0.7.4, 2026-12-29, not released yet. A finished point is deleted here and gets its line in `changelog.txt`.

## Next version
- [ ] Unzip: read ZIP64 sizes. A zip with a file over 2 GiB made by a new Python stopped Install for minutes.
- [ ] The update page says "Android ... stays" also when no Android is installed.
- [ ] Rescue for "DO NOT RESTART": put a saved partition table back from the screen. The web page promises it.


## Waiting for a tester
- [ ] ugg: the tester's modem partition is an empty FAT32, as our Wipe or a format to vfat leaves it (one tap until 0.7.4). To put back: modem from a backup, or NON-HLOS.bin of the phone's stock ROM. Then: Wi-Fi, SIM, and does LineageOS 24 still loop?
- [ ] ugg: with 7.4 the chip at 0x38 (FocalTech) answers with id 00; with 4.19 the same phone has a Goodix (9157) at 0x5d.
- [ ] 0.7.4 on the Redmi Note 5A Prime (ugg): starting LineageOS 24 with Linux 7.1.3; its /data unlock, USB drives, `RAMDISK_END_MAX`.
- [ ] The general profile msm89x7 (rolex, riva, ugglite, land, prada), with 4.19.

## Not tried yet
- [ ] fastbootd: `flashall`, `update`, and from Windows.
- [ ] Plugins with 4.19: exFAT and internal storage as the download folder.

## Open questions
- [ ] Android 7 beside a newer Android: Android 15 gives the shared `persist` partition labels that Android 7 does not know. Its
      modem then cannot reach its files and the phone restarts after 48 s, also when the phone's own bootloader starts it. With the
      labels set back it runs. RobustBoot could let the starting Android set them again; that writes to `persist`: to be decided.
- [ ] USB drops off under load with every kernel; a hub's power supply makes it worse, the cause is not known.
- [ ] 7.4 makes small files 22 % slower than 4.19 ([KERNEL.md](KERNEL.md)).
- [ ] What deep sleep saves in battery: to be measured without a cable.

## Later
- [ ] Plugin kinds and rights marked *reserved* in [design/ADDONS.md](design/ADDONS.md).
- [ ] Magisk modules: taken out in 0.7.1, never tested.
- [ ] Program comments that still name another recovery: reword.

Decided against: a stronger hash for the lock's PIN, a warning when another phone's backup is restored, letters beyond Latin ones.
