# Boot menu: several systems on one phone

At power-up a menu shows the installed systems and where each is stored; the chosen one starts.

## Where RobustBoot sits
The bootloader starts the **boot** partition on a normal power-up. RobustBoot in boot is therefore first every time:

```
power on → bootloader → boot = RobustBoot ─┬─ the menu; after the countdown the default system starts
                                           ├─ a system chosen in the menu
                                           └─ Volume Down held, or "RobustBoot" in the menu → RobustBoot itself
Volume Up + Power → recovery = RobustBoot
```

| Setting (Boot) | Values | Default |
|---|---|---|
| show the menu | always, only with more than one system, only with Volume Up held | always |
| wait | seconds until the default starts | 30 |
| remember this choice | the system started last becomes the default | on |

They are in `/cache/robustboot/settings.conf` (`bootmenu_show`, `bootmenu_wait`, `bootmenu_remember`, `boot_default`).

## Boot items
A system in the menu is a folder: no system and no partition is assumed.

```
/cache/robustboot/items/<id>/boot.img   its boot image
                            /item       name=, kind=, kernel=, where=, sha256=
                                        uses=<partition>:<role>,...   roles: sys, data, meta, ...
                                        os=                           what a Linux calls itself (its os-release)
/cache/robustboot/made                  the partitions RobustBoot made
/cache/robustboot/gpt/                  the partition table before each change
```

/cache is used because it can be read at power-up without unlocking anything.

## Which system a package holds
`core/scripts/os-types.conf` lists the kinds RobustBoot can install, one line each: how a package is recognised, the partitions it needs, its installer.

| Kind | Recognised by | Shown as | Partitions of its own |
|---|---|---|---|
| Android | `dynamic_partitions_op_list` in the zip | the ROM's name | system, data, metadata |
| Android without a super partition | `system.transfer.list` in the zip | the ROM's name | system, data, every other partition its updater-script writes, metadata since Android 10 |
| Sailfish OS | `hybris-boot.img` in the zip | after installing: the name and version in its `os-release` | system, data |
| Ubuntu Touch | the file name, `device-*.tar.xz` | Ubuntu Touch | system, data |
| Linux | `rootfs.img` in the zip | the name in the zip's own `os-release` | one |

**A Linux zip** (since 0.7) needs no change in RobustBoot for a new distribution. It holds:
- `META-INF/com/google/android/update-binary`: writes `by-name/<its partition>` and `by-name/boot`; RobustBoot points both at the item's own places
- `rootfs.img`: shows that it is a Linux
- `os-release`: the distribution's file of that name; `PRETTY_NAME` becomes the name on the install screen and in the menu
- its boot image says `root=PARTLABEL=<its partition>`

After the installer RobustBoot writes the item's partition into that `root=` and into `/etc/fstab`, and grows the file system to fill it. Installing over another
system replaces it: everything in it is erased, and the screen says so.

**An Android zip without a super partition** writes to partitions by name (`system`, vendor often to `cust`), and its fstab mounts
those names. The new system's partitions carry names of the same length or shorter (`cus2` for `cust`), so RobustBoot puts them
into the fstab in place: in a second archive behind the boot ramdisk, and in vendor's own `/etc/fstab.*`. All of this is checked
before the partition table is touched.
- **A second bootloader** (lk2nd) may lie at the start of its boot image, with the system's own image 512 KiB behind it. The item
  keeps both. RobustBoot starts the system's image itself and reads the panel table in that bootloader's device trees: `rb-fdt` puts
  the phone's real panel into the system's tree and switches its touch controller on, as that bootloader would.
- **A zip for another phone name** is stopped before anything is written, unless "install it anyway" is on; then the installer
  finds the name it asks for, and only while it runs.
- **Not possible yet**: updating such a system in place. Installing the newer zip as a new system works.

## Starting a system
`core/scripts/rb-kexec-boot.sh` loads the system's kernel, ramdisk and its own device tree for this phone into memory and jumps
to it (kexec). The command line is the one the bootloader would give. **Neither boot nor recovery is written.**

**A fresh start.** After /data was unlocked or Wi-Fi was on, RobustBoot writes the choice to `/cache/robustboot/start-next`,
restarts itself and starts the system first thing. At power-up remembered Wi-Fi waits until the menu is left for Home.

**A system that does not start.** `/cache/robustboot/last-start` holds the time and name of each start. A phone that is
back within two minutes shows the menu without a countdown, unless somebody restarted it on purpose.

### What the hand-over needs, and how it was found
The rule is the same for every system: hand the phone over as the bootloader would. What broke it on santoni, one test each:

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
had the same sha256 before and after each. Not tried: a SIM, a day of use, ugg. Ubuntu Touch starts from 7.4 the same way (2026-12-27).

**Old kernels (3.18).** Newer kernels forgive a difference, these do not. Found with Sailfish OS (3.18.102), 2026-12-24:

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

## RobustBoot in boot
| | What happens |
|---|---|
| **Install** | What boot holds becomes the first boot item, compared with the partition by sha256. Then RobustBoot is copied from recovery into boot and read back |
| **Update** | A new RobustBoot goes to recovery; Boot then offers to put the same one into boot. The boot items stay |
| **Uninstall** | A boot item's image is checked against its sha256 and written back into boot; that system then starts directly |

Recovery keeps RobustBoot whatever happens to boot. A system's own updater may write boot and so replace RobustBoot there:
it can be installed again from recovery.

## Installing a system
| Into | What happens |
|---|---|
| a system in the menu, or the phone's own partitions | the zip's installer runs; its boot image goes into the item, RobustBoot stays in boot |
| a new system | partitions of its own, and an item of its own |

The zip's installer runs as written, but the names of the partitions it asks for point to the item's own. Partitions the phone
needs are locked in the kernel meanwhile. Install lists what a zip writes; each part can be left out.

**Suggested sizes** are read from the zip: an Android zip names its system partitions and their sizes
(`dynamic_partitions_op_list`), any other is judged by its unpacked size. The suggestion can be changed.

## How an Android zip decides partition sizes (measured on the LineageOS 22.2 zip)

- The **physical partitions** (GPT: system 3 GiB, cust 512 MiB, userdata 24.5 GiB, ...) were set by Xiaomi; the zip
  never changes the GPT.
- **Inside super** the zip decides: its `dynamic_partitions_op_list` removes all groups, adds group `mi8937_dynpart`
  (max 3 753 902 080 bytes = system + cust as one super), and resizes system 1.01 GiB, vendor 275 MiB, product
  1.70 GiB, odm 4 MiB, system_ext 466 MiB: 3.45 GiB in all.
- **userdata** is whatever the GPT gives it; the zip does not size or format it (a factory reset formats it).

So a second Android needs a partition of its own for those logical partitions, one for its data and one for its metadata.

## Partitions
- Each disk is drawn to scale, with the system that uses each partition. Protected and identity partitions cannot be chosen.
- Before a change the table is saved, also to the SD card (`RobustBoot-tables`). The change is tried on a copy first and
  written only when every other entry is the same, byte for byte, and no entry in the middle would be empty. What was written is
  read back; if it is not right, the old table is put back at once (`gpt_write` in `partitions.sh`).
- A Linux may live in **userdata** itself. Its entry says so (`userdata:sys`): it is then not mounted as `/data`, a factory
  reset is refused, and wiping internal storage names the system it erases.
- **The phone's own disk keeps its table without holes.** Qualcomm's first boot stage stops reading at the first empty entry, and
  the phone no longer starts (santoni, 2026-12-16). So **unallocate** closes the
  gap: the entries after a removed one move up in the table (their number changes, not their place). Only partitions
  RobustBoot made move, since systems find them by name; the phone's own keep their numbers and are emptied instead.
- **Resize** takes unallocated space on both sides. After the partition: only its end changes. Before it: its bytes are
  copied to a partition made there (`rb_move`), read back and compared; then one write of the table gives it the new
  place. Until then the old one is whole. Its files need as much space before it as it is large; an ext4 one is first
  made smaller if its files allow it.
- A partition made smaller or larger keeps its files, or is formatted:

| File system | Files kept when made smaller? | How |
|---|---|---|
| f2fs, encrypted or not | yes | /data is unlocked first, then the kernel's own f2fs resize moves the files (`core/rb-f2fs`); then the table entry |
| ext4, not encrypted | yes | `e2fsck`, `resize2fs`, then the table entry |
| ext4 under metadata encryption, anything else | no | only formatting |

Files are moved: a power cut in the middle can damage them, so charger in and a copy made first.

Why only the kernel can do it on an encrypted phone: Android here has two layers. **Metadata encryption**
(`dm-default-key`) covers the whole partition, keyed by sector; **file-based encryption** (FBE v2,
`inlinecrypt_optimized`) encrypts each file's contents, keyed by inode and logical block, so its blocks can be moved.
But a file's blocks skip the dm-default-key layer. A tool outside the kernel that read them through dm-default-key
would "decrypt" what was never encrypted by it and write it back changed. The f2fs kernel code moves them raw (it
must do this anyway for its own garbage collection, before you unlock the phone), so the kernel's shrink is safe.
