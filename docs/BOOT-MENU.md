# Boot menu (multi-boot)

Goal: several systems on one phone (LineageOS, a Sailfish test build, ...). At power-up a menu shows them and
where each one is stored; the chosen one starts, and the choice can be saved as the default.

## Where RobustBoot sits

The bootloader (LK on santoni) always starts the **boot** partition on a normal power-up. So RobustBoot goes in
boot, and every power-up passes through it:

```
power on → LK → boot partition = RobustBoot ─┬─ one system, or the saved default after the countdown → start it
                                             ├─ menu (more than one system, or Volume Up held) → start the chosen one
                                             └─ Volume Down held, or chosen in the menu → RobustBoot itself
```

The systems' own boot images (kernel, ramdisk, command line) are **boot entries**, stored as files:

```
<store>/RobustBoot/boot/<id>/boot.img     the system's boot image, unchanged
                           /entry.prop    name, kind, sha256 of boot.img, added (date)
<store>/RobustBoot/boot/menu.prop         default=<id>, show=multi|always|key, wait=<s>, remember=0|1
```

`<store>` must be readable at power-up without unlocking anything: the SD card or /cache (both ext4/vfat,
not encrypted). /data is not usable here (encrypted until the PIN). Phones without an SD card use /cache.
LineageOS's original boot image becomes the first entry when RobustBoot is installed to boot (it is stored first,
and the snapshot already holds a copy).

## Starting a system: kexec

RobustBoot's kernel loads the entry's kernel and ramdisk into memory and jumps to it (`kexec`), passing:
- the entry's command line plus what LK adds at boot (serial number, verified-boot state, board id),
- this phone's device tree as LK patched it (`/sys/firmware/fdt`), when the entry's kernel is built from the same
  tree; otherwise the matching DTB from the entry's own appended DTBs.

No partition is written to start a system. arm64 kexec parks the other CPUs through PSCI (santoni: PSCI 1.0).

The known risk on Qualcomm: chips the first kernel started (display, modem, Wi-Fi) are not reset before the second
kernel takes over. RobustBoot keeps the modem and Wi-Fi off when a system is about to be started.

### Tested on santoni, 2026-12-14 (RAM only, nothing written)

1. `fastboot boot` of TWRP's ramdisk with the RobustBoot kernel (`CONFIG_KEXEC=y`, kernel patch
   `0001-kexec-rename-legacy-cpu_soft_restart`): booted, display and touch work, `/sys/firmware/fdt` present.
2. `kexec -l` LineageOS's kernel (unpacked from the backed-up boot.img) and ramdisk, with Lineage's full command
   line (`meta/cmdline.txt`) and the running device tree; `kexec -e`.
3. adb came back in Android after ~42 s; `uname -r` = Lineage's own kernel (`4.19.325-Mi8937v2-65533-...`);
   `sys.boot_completed=1` at 48 s uptime; modem up (same baseband version as a normal boot), Wi-Fi on with
   `wlan0`, lock screen drawn after waking the screen. SIM ABSENT, the same as a normal boot (no SIM fitted).

Still to check before relying on it: touch, suspend/resume and a day of use in a kexec-started LineageOS, and
starting LineageOS from RobustBoot's own ramdisk once it exists (this test used TWRP's).

The kexec tools need `--dtb` left out (the running device tree is used) and an uncompressed `Image`: rb-tools'
kexec is built without zlib, so RobustBoot unpacks `Image.gz-dtb` first (tools/host/bootimg.py does the same).

### If kexec does not work on a device: launch slot

Fallback using only the bootloader's own behaviour: RobustBoot copies the chosen boot image into the
**recovery** partition (only when it differs, checked by sha256) and reboots with reason `recovery`; LK then
starts it. Costs: a second trip through LK (~10 s), and the recovery partition is no longer a recovery
(RobustBoot in boot replaces it). Caveat: a system that reboots "to recovery" (OTA, `init_fatal_reboot_target`)
comes back to itself; RobustBoot rewrites that command-line option when it fills the slot.

## Safety

- Before starting an entry, RobustBoot writes "trying <id>" to its own state. If the next power-up comes from a
  crash or watchdog (power-on reason, pstore) while "trying" is set, the menu is shown instead of the countdown.
- Holding Volume Down at power-up always gives RobustBoot; holding Power+Volume Down still gives LK's fastboot.
- Charger mode (plugged in while off): LK starts boot with `androidboot.mode=charger`; RobustBoot starts the
  default entry with that mode so its charging screen appears. (On `fastboot boot`, LK appends that word even
  when it is not true: RobustBoot uses the power-on reason, see PLAN.md.)
- Entries are checked against their sha256 before every start.

## Installing a system

Install (a zip, or a sideload) asks **Install to**:
- **an existing system** in the boot menu (an update): it replaces that system; its entry gets the new boot image;
- **a new system**: it gets its own space and its own entry.

Every installer writes its boot image to the `boot` partition. With "Keep RobustBoot in boot" (on by default) rbd
gives the installer a file in place of `boot` and stores that file as the system's entry. RobustBoot stays in boot.
LineageOS's own updates go the same way (through RobustBoot's Install), not through Android's updater, which would
replace RobustBoot.

### Where a new system lives (chosen when installing)

A system needs a root filesystem and its own data. On santoni super (3.5 GiB) is full and userdata (24.5 GiB)
takes the rest of the eMMC; LineageOS's /data is encrypted, so another system cannot share it.

| Choice | What happens | Cost |
|---|---|---|
| **Internal storage: a new partition** (the default) | userdata, the last partition, is made smaller; the new partition goes after it (GPT edit of the last entries only) | erases LineageOS's data (apps, settings, internal-storage files); a snapshot is made first; LineageOS keeps at least 8 GiB |
| **SD card: an ext4 partition** | the card becomes vfat (your files) + ext4 (the system); files are copied off and back | slower; the system is missing from the menu without the card; files must fit in what is left |
| Inside LineageOS's data | not offered yet | needs Android's encryption keys outside Android |

The size is chosen in 4 GiB steps (4 to 16). The screen refuses a place that cannot hold the size.
The new system's kernel command line is pointed at its partition (by GPT/partition label), so it does not depend on
partition numbers.

Removing a system deletes its entry and frees its space (internal: userdata can grow back only by formatting it).

## Installing RobustBoot into boot, and uninstalling it

RobustBoot normally starts first from the **recovery** partition (Volume Up + Power), while boot still holds the
system's own image. rbd reads what boot holds from the image header and ramdisk (RobustBoot's ramdisk carries a
marker) and reports `boot_holds=robustboot|...` or `boot_holds=os|<name>|<kernel>|<bytes>`. When boot does not hold
RobustBoot, Home shows "RobustBoot is not in boot yet" and Boot offers **Install RobustBoot to boot**.

### Install: why the current system keeps booting

1. **Checks, before any write:** boot holds a valid Android boot image (header, kernel, ramdisk sizes); RobustBoot's
   image fits in the boot partition; /cache and the SD card have room for the copy; battery is not low.
2. **Save the system's boot image, unchanged:** the used part of boot (header + kernel + ramdisk + dtb, here 21.8 MiB)
   is copied to `RobustBoot/boot/<id>/boot.img` on /cache **and** the SD card. Both are read back and their sha256
   compared with the partition's. The entry (`entry.prop`: name and version from the system's build props, kernel
   version, sha256) becomes the default. Anything Magisk patched into that image is kept as it is.
3. **Write RobustBoot to boot** (the same image as in recovery), read back, compare. If the compare fails, the saved
   image goes back into boot and the install stops: the phone is as it was.
4. **Next power-up:** with one system there is no menu (`bootmenu_show=multi`); RobustBoot starts the system with
   kexec. The system gets the same kernel, ramdisk and device tree, and the same command line it would get from LK:
   the image header's cmdline plus the parameters LK appends (`androidboot.serialno`, `androidboot.baseband`, ...),
   which rbd takes from its own /proc/cmdline. This is the setup tested on santoni (LineageOS 22.2 booted fully).
5. **First start is watched:** a "trying" marker is written before kexec and cleared by the system reaching
   boot_completed (an init hook in the saved ramdisk is not needed: rbd checks on the next power-up whether the
   last start got through). If it did not, the next power-up shows the menu instead of trying again.

The safety net is recovery: it keeps RobustBoot whatever happens to boot, so Volume Up + Power always reaches it,
and from there the saved image can be put back.

**Updates.** A system update from RobustBoot's Install updates the entry and leaves RobustBoot in boot. An update
from inside Android (OTA/updater) writes boot and replaces RobustBoot: the phone then simply starts the updated
system on its own; RobustBoot in recovery sees `boot_holds=os` and offers the install again, saving the new image.

### Uninstall

Offered on the Boot screen while RobustBoot is in boot (from recovery, or from boot itself). The user picks which
system goes back (the default is preselected).
1. The saved image's sha256 is checked against `entry.prop` (falls back to the second copy).
2. It is written to boot, read back and compared; written again if different.
3. Next power-up: LK starts that system directly, exactly as before RobustBoot. RobustBoot stays in recovery.
Other systems' entries and partitions are kept (option "Keep the saved boot images"); they cannot be started until
RobustBoot is installed again.

