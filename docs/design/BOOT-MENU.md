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

### Neither boot nor recovery is written to start a system (2026-12-23)

From 2026-12-15 to 0.5.8 a system was started through the recovery partition (the "launch slot"): its boot image was
copied there, the phone restarted into it, and RobustBoot was copied back. That is gone. RobustBoot in boot and in
recovery changes only when it is updated; `core/scripts/rb-kexec-boot.sh` starts every system, from any kernel
RobustBoot runs on (4.19, mainline).

Why kexec had failed on santoni since 2026-12-15, one test each:

| What was seen | Cause | Now |
|---|---|---|
| the next kernel resets 0.1 s into its start, right after `scm call IOMMU_SECURE_PTBL_INIT failed` (-8) | the 4.19 kernel had given TrustZone memory for secure IOMMU page tables: locked until a cold start, and free RAM to the next kernel. Whether it was touched depended on where it lay: some starts worked, large ramdisks failed | RobustBoot's 4.19 does not ask for them (kernel patch 0003); mainline never did |
| the next kernel resets when it powers up Wi-Fi | the Wi-Fi chip runs on its own and was still on | only a fresh start hands over, see below |
| mainline: the next kernel's ramdisk is damaged now and then | the USB controller stayed on the bus and wrote received data into memory (chipidea has no shutdown) | `rb-reboot kexec` takes the gadget off the controller first |
| EvoX's kernel runs, but no picture: surfaceflinger restarts for ever, or a panic in `mdss_dsi_wait4active_region` | the display was off at the jump. The next kernel can only go on from a running one | the display stays on, black, reading no memory (patch 0004; `rb-reboot` holds it open). Mainline never touches it |
| mainline refused: "this phone's device tree suits 7.4 kernels" | the running tree was passed on | `rb-fdt` takes the system's own tree for this phone and fills in what the bootloader would |

The watchdog also gets one longer period for the jump (patch 0002, a precaution): it stays on, so a system that hangs
while starting still ends in a restart, back to RobustBoot.

Tested on santoni 2026-12-23 with EvoX (4.19.325), three starts each from RobustBoot's 4.19 and from mainline 7.4: start
finished after 54-60 s, lock screen drawn, screen off and on, Wi-Fi on, no display fault in the log; boot and recovery
had the same sha256 before and after each. Not tried: a SIM, a day of use, ugg.

**Old kernels (3.18), since 2026-12-24.** The rule is the same for every system: hand the phone over as the bootloader
would. Newer kernels forgive a difference, the 3.18 ones do not. Three were left, found with Sailfish OS (3.18.102):

| What was seen | Cause | Now |
|---|---|---|
| (found first, may not have mattered alone) the kernel lay 64 MiB above the start of RAM | kexec keeps off what the running kernel lists as reserved, its own inside too; a kernel before 4.6 loses the memory below itself | `rb-kexec-boot.sh` gives kexec the list without them when the kernel's header asks for the start of RAM |
| it waits for ever in `msm_rpm_dev_probe` | the channel to the RPM (power and clocks) was still open: 3.18 waits for it to be opened | closed at the jump (mainline: `smd-rpm`; 4.19: patch 0007) |
| any system, rarely: stuck for ever in `spmi_pmic_arb_probe`, 0.08 s into its start | an interrupt of the power chip that RobustBoot had switched on came between the two kernels; the next one does not know it and answers it for ever, feeding the watchdog meanwhile | all of them off at the jump (mainline: `spmi-pmic-arb`; 4.19: patch 0008) |
| it stops dead in `clock_a53_probe` | it reprograms the CPU PLLs, and a cluster still ran on one | both clusters go to GPLL0 at the jump, where the bootloader leaves them (mainline: `apcs-msm8916`; 4.19: patch 0007) |

Tested on santoni from both kernels: Sailfish OS 2.1.4 up to its home screen, Wi-Fi up, 18 to 20 s after the tap; InfinityX
(4.19) three starts from mainline and two from 4.19, as before.

How such a thing is found: `ramoops.mem_address=... ramoops.console_size=...` on the next kernel's command line gives it an
uncached log in memory that RobustBoot has reserved; after the reset it is read with a kernel built without
STRICT_DEVMEM. (`__log_buf` survives too, but its last lines are still in the CPU's cache: they mislead.)

**A fresh start.** After /data was unlocked or Wi-Fi was on, RobustBoot writes the choice to `/cache/robustboot/start-next`,
restarts itself and starts the system first thing. At power-up remembered Wi-Fi waits until the menu is left for Home.

**A system that does not start.** `/cache/robustboot/last-start` holds the time and name of each start. A phone that is
back within two minutes shows the menu without a countdown.

## Safety

- Before starting an entry, RobustBoot writes "trying <id>" to its own state. If the next power-up comes from a
  crash or watchdog (power-on reason, pstore) while "trying" is set, the menu is shown instead of the countdown.
- Holding Volume Down at power-up always gives RobustBoot; holding Power+Volume Down still gives LK's fastboot.
- Charger mode (plugged in while off): LK starts boot with `androidboot.mode=charger`; RobustBoot starts the
  default entry with that mode so its charging screen appears. (On `fastboot boot`, LK appends that word even
  when it is not true: RobustBoot uses the power-on reason, see docs/history/PLAN.md.)
- Entries are checked against their sha256 before every start.

## Installing a system

Install (a zip, or a sideload) asks **Install to**:
- **an existing system** in the boot menu (an update): it replaces that system; its entry gets the new boot image;
- **a new system**: it gets its own space and its own entry.

Every installer writes its boot image to the `boot` partition. With "Keep RobustBoot in boot" (on by default) rbd
gives the installer a file in place of `boot` and stores that file as the system's entry. RobustBoot stays in boot.
LineageOS's own updates go the same way (through RobustBoot's Install), not through Android's updater, which would
replace RobustBoot.

### Boot items (generic: no OS or partition is assumed)

A **boot item** is a name in the menu, the boot image it starts, and the partitions it uses
(`bootuses=<id>|<partition>:<role>,...`; roles: sys, data, cache, fw, meta). The system found in boot when
RobustBoot is installed becomes the first item and the default; rbd reads its name from its build props and what it
uses from its fstab. Anything else is made with **Add a system** (Systems screen, or "New system" in Install):

1. **Name**: typed by the user; it is only what the menu shows.
2. **Its partition** ("Choose a partition"): the storage (Internal eMMC, SD card, USB drive) and a map of its
   partitions to scale, read live on the phone (/proc/partitions, sysfs, each superblock read-only), with each
   partition's filesystem and which boot item uses it. Locked and not selectable: the guard's protected and identity
   partitions, boot and recovery, hardware firmware (fw) and encryption metadata (meta). For the chosen one:
   - **Format it** (ext4 or f2fs): everything in it is lost;
   - **Resize it**: shrink it and add a new partition after it (old keeps at least 1 GiB, new at least 2 GiB); the
     shrunk partition is formatted at its new size, so everything in it is lost;
   - **Use it as it is**: only an ext4/f2fs/empty partition no boot item uses;
   - **unallocated space** (1 GiB or more) gets a new partition, nothing is lost.
   A red card says what is lost, per boot item using it: sys, it no longer starts; data, it starts like new (resize)
   or both systems would write to it (format: resize is preselected instead); cache, rebuilt. vfat/exFAT: the files
   stored there.
3. **What it starts**: a zip installed into it, or a boot image; can be done later from Install.

Saving writes nothing. The partition is prepared when the first zip or image is installed into the item, after a
snapshot of the partition table.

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

## Rules that apply everywhere

- **Critical and do-not-touch partitions are never shown or offered** outside Backup & Restore > Advanced: the guard's
  `protected` (bootloader, firmware) and `identity` (IMEI, calibration, keys) classes. One function (`rb_hidden`)
  filters every list: Partitions, the partition sheet, Flash image, the system picker. On
  the disk map they are grey and cannot be tapped. On santoni that is 36 of 49 partitions.
- **Multi-boot asks for RobustBoot in boot first.** While boot still holds a system's own image, the Boot screen,
  Add a system and the install checkpoints show "Multi-boot needs RobustBoot in boot", why, and that installing it
  breaks nothing (the system's boot image is kept byte for byte and starts as before; a failed step puts boot back;
  uninstall at any time). The system in boot is still listed as the first boot item ("starts directly").
- **Partitions** (Storage tab, and the Systems screen): read live each time; every disk to scale, then each partition as a block coloured by the system using it; what each system uses with sizes, boot and
  recovery, what no boot item uses, unallocated space, and how many partitions are not shown.

## Checkpoints before installing into a new boot item

Install shows "Check before installing" instead of the slider when the target is a new boot item:
1. **Size**: what the zip needs, read from the zip on the phone (read-only). Android zips: the
   `dynamic_partitions_op_list` (`resize <partition> <bytes>`) plus at least 2 GiB for its data; other zips: their
   unpacked size. Too small: the install is blocked, only "Change the size or partition" is offered. The partition
   picker shows the same check next to the size.
2. **Partition**: disk, name, size, filesystem, which boot item uses it; never a critical one.
3. **Resize / format**: before and after sizes, that it is formatted, what the other system loses.
4. **Snapshot first**: the partition table and boot items.
5. **Acknowledgement**: "I copied off what I need from <partition>" must be ticked before the slider works.

## How an Android zip decides partition sizes (measured on the LineageOS 22.2 zip)

- The **physical partitions** (GPT: system 3 GiB, cust 512 MiB, userdata 24.5 GiB, ...) were set by Xiaomi; the zip
  never changes the GPT.
- **Inside super** the zip decides: its `dynamic_partitions_op_list` removes all groups, adds group `mi8937_dynpart`
  (max 3 753 902 080 bytes = system + cust as one super), and resizes system 1.01 GiB, vendor 275 MiB, product
  1.70 GiB, odm 4 MiB, system_ext 466 MiB: 3.45 GiB in all.
- **userdata** is whatever the GPT gives it; the zip does not size or format it (a factory reset formats it).

So a second Android needs its own space for those logical partitions (an image of a super) plus its own data and
metadata; rbd has to map them with device-mapper so the zip and the system find them. A Linux system needs one root
partition. This is why the size check reads the zip.


## The zip suggests a plan

When a zip is queued in Install, Plan partitions shows a card "Suggested by the zip", read from the zip on the phone
(read-only):

- Android zip (has `dynamic_partitions_op_list`): a new **system** partition of the op list's total + 10%, rounded up
  to whole GiB, and a new 4 GiB f2fs **userdata**. For LineageOS 22.2 on santoni: system 4 GiB (3.45 GiB asked),
  userdata 4 GiB.
- Any other zip: a new **root** partition of 1.5 x its unpacked size (at least 2 GiB) and a 2 GiB **home**.
- If the chosen disk has too little unallocated space, the largest partition that may be shrunk gives the difference. It is
  never a critical or do-not-touch partition, never a locked one, and never one holding another system's OS
  ("sys" role); it keeps at least 1 GiB. On santoni that is userdata (it is erased; LineageOS starts like new).

"Use this suggestion" replaces the plan; every partition can still be changed or removed afterwards, and leftover
space stays free. The install check also offers "Plan partitions (the zip suggests them)" when nothing is planned.

## Shrinking a partition and keeping its files

Making room usually means shrinking a partition that is in use, most often the current Android's userdata. The
shrink offers **Keep its files** whenever that can be done safely, and **Erase it** (quicker) always.

What decides it is the filesystem and how it is encrypted. Facts come from the model line
`fsinfo=<partition>|<fs>|<encryption>|<used bytes>`, which preview.sh builds from the backup's mounts, getprop and
`meta/df.txt` (rb-backup.sh now records `df -k /data`); on santoni: `fsinfo=userdata|f2fs|metadata|7899062272`.

| Filesystem | Files kept? | How |
|---|---|---|
| f2fs (encrypted or not) | yes | unlock metadata encryption first (keymaster; **no PIN needed**), mount, then the kernel's own f2fs shrink (`F2FS_IOC_RESIZE_FS`) moves the files that sit past the new end; unmount, check, then shrink the partition entry |
| ext4, unencrypted | yes | `e2fsck`, then `resize2fs` (unmounted), then the partition entry |
| ext4 under metadata encryption | no | only erasing |
| anything else | no | only erasing |

Why only the kernel can do it on an encrypted phone: Android here has two layers. **Metadata encryption**
(`dm-default-key`) covers the whole partition, keyed by sector; **file-based encryption** (FBE v2,
`inlinecrypt_optimized`) encrypts each file's contents, keyed by inode and logical block, so its blocks can be moved.
But a file's blocks skip the dm-default-key layer. A tool outside the kernel that read them through dm-default-key
would "decrypt" what was never encrypted by it and write it back changed. The f2fs kernel code moves them raw (it
must do this anyway for its own garbage collection, before you unlock the phone), so the kernel's shrink is safe.

Checked on santoni's LineageOS 22.2 kernel (4.19.325): it contains the f2fs resize code (its messages
"Should run fsck to repair first" and "resize_fs failed, should run fsck to repair!", and the CP_RESIZE checkpoint)
and dm-default-key. The /data mount has `inlinecrypt`; getprop has `ro.crypto.metadata.enabled=true`.

Limits:

- The partition keeps what it holds + 10% + 1 GiB (userdata on santoni: 7.4 GiB used, so at least 9.1 GiB).
  The used size is measured again after unlocking; if the chosen size no longer fits, nothing is changed.
- Only the end moves; the partition start stays, so nothing else on the disk shifts.
- Files are moved: a power cut in the middle can damage them. The install check asks for the charger and a copy of
  what cannot be lost ("Charger in, copy made").
- Not done yet: rb-decrypt (unlocking metadata encryption) and the resize in rbd. Nothing is shrunk today.

An existing partition given a role keeps its name (systems find partitions by name). A partition that holds part of
another system (on santoni, cust is half of LineageOS's super) is flagged in red when it would be formatted.

## Install: what the zip writes

After a zip is chosen, Install lists every partition its install script (`updater-script`) writes, read on the phone
without unpacking anything: `block_image_update(map_partition("X"))` lines are partitions inside super (size from the
zip's `dynamic_partitions_op_list`), `package_extract_file("F.img", "/dev/block/.../P")` lines are raw images. Each
has a checkbox, ticked by default; unticking one says what that costs (an old vendor with a new system may not start).

"Install to" picks what they are written to:

- **Update <system>**: its own partitions (inside super; boot goes into the boot menu when RobustBoot is in boot).
- **Add a system (multi-boot)**, four steps: 1 System (the package), 2 Disk (each drawn with whether it fits), 3 Room (free space, space taken from one partition, or replacing a system; hand editing behind a link), 4 Confirm (name, default, what will happen). Before: choose eMMC, SD card or USB; the partitions are planned there from the zip (shrinking
  a partition if needed, with whether its files are kept), and every listed write goes into them. Boot is kept for the
  menu; the boot partition is not touched.

## Orientation

Settings > Display > **Orientation**: 0°, 90°, 180° or 270° (clockwise). Saved in `/cache/robustboot/settings.conf`, so
it survives a restart. The display is turned in software by LVGL, touches are turned to match, and every screen is laid
out again for the new width and height. There is no auto-rotate: phones whose accelerometer sits behind a sensor DSP
(santoni: see its NOTES.md) have none readable in recovery, and a fixed angle behaves the same on every phone.

## Large ramdisks

The limit found 2026-12-14 (a 17 MiB ramdisk restarted the phone) was the TrustZone memory above. A 9.6 MiB ramdisk starts
every time since; 17 MiB has not been tried again.
