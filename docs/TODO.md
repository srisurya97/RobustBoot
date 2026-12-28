# To do

State: 0.7.4, 2026-12-28, not released yet. A finished point is deleted here and gets its line in `changelog.txt`.

## Next version
- [ ] Unzip: read ZIP64 sizes. A zip with a file over 2 GiB made by a new Python stopped Install for minutes.
- [ ] The update page says "Android ... stays" also when no Android is installed.
- [ ] Rescue for "DO NOT RESTART": put a saved partition table back from the screen. The web page promises it.
- [ ] Debug plugin: a plugin that collects the logs and states of a system that does not work into one zip to send. The sandbox shows a plugin none of that, so it needs a right of its own (*reserved* in [design/ADDONS.md](design/ADDONS.md)): RobustBoot collects and masks, the plugin only asks for it and shows the file. Until then: the script RobustBoot-Debug.

- [ ] Sideload with two systems: the page names the system whose storage is open, the script takes the default one's boot image. Both must be the same one, chosen on the page.

## Waiting for a tester
- [ ] ugg: "no Wi-Fi firmware (wcnss) on the modem partition" with 0.7.3-testver, where older versions had Wi-Fi. That code had not changed: what is on the partition?
- [ ] ugg: with 7.4 the chip at 0x38 (FocalTech) answers with id 00; with 4.19 the same phone has a Goodix (9157) at 0x5d.
- [ ] 0.7.4 on the Redmi Note 5A Prime (ugg): starting LineageOS 24 with Linux 7.1.3; its /data unlock, USB drives, `RAMDISK_END_MAX`.
- [ ] The general profile msm89x7 (rolex, riva, ugglite, land, prada), with 4.19.

## Not tried yet
- [ ] The start of a second Android beside the first (its data's security label is repaired since 0.6.2).
- [ ] fastbootd: `flashall`, `update`, and from Windows.
- [ ] Plugins with 4.19: exFAT and internal storage as the download folder.

## Open questions
- [ ] USB drops off under load with every kernel; a hub's power supply makes it worse, the cause is not known.
- [ ] 7.4 makes small files 22 % slower than 4.19 ([KERNEL.md](KERNEL.md)).
- [ ] What deep sleep saves in battery: to be measured without a cable.

## Later
- [ ] Plugin kinds and rights marked *reserved* in [design/ADDONS.md](design/ADDONS.md).
- [ ] Magisk modules: taken out in 0.7.1, never tested.
- [ ] Program comments that still name another recovery: reword.

Decided against: a stronger hash for the lock's PIN, a warning when another phone's backup is restored, letters beyond Latin ones.
