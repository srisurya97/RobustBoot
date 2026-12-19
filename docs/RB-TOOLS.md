# rb-tools: RobustBoot's static userspace toolset

Up-to-date tools from upstream sources, built **static** for aarch64 and **verified on the phone's
4.19 kernel**. They work the same in RobustBoot, TWRP, rooted Android and (later) the Sailfish
boot image, because they depend on no libraries on the device.

## Compatibility rules
| # | Rule | Why |
|---|---|---|
| C1 | `-march=armv8-a` (generic ARMv8.0) | Cortex-A53 in the Snapdragon 435; no ARMv8.1+ instructions (LSE atomics and so on) |
| C2 | Fully static, musl libc (Alpine) | No dependency on bionic, the Android linker or the Sailfish glibc; the same binary everywhere |
| C3 | Must run on **kernel 4.19** | Tools may try newer syscalls (`openat2`, `clone3`, `fsopen`/new mount API, `io_uring`, `close_range`). Every tool is run on the phone; a tool that fails without a fallback is patched, configured differently or pinned to an older version |
| C4 | **Format profiles for 4.19** | New `mkfs` defaults can create filesystems 4.19 can't mount. RobustBoot formats only with the profiles below, and each profile is proven by mkfs → mount on the phone → write/read → fsck |
| C5 | Installed in `/rb/bin`; **TWRP uses them only after proof** | TWRP calls `/system/bin/{mke2fs,e2fsck,resize2fs,make_f2fs,fsck.f2fs,sgdisk,...}` with fixed arguments. For each of those, the test suite runs TWRP's **exact command lines** (taken from `bootable/recovery`) with our build on the phone. If the result is correct (exit code, mountable on 4.19, fsck clean), TWRP's name becomes a link to the rb-tools binary; otherwise TWRP keeps its own. The list of replaced tools is recorded per release |
| C6 | Size budget | Core set in the ramdisk (a few MB, compressed); the extended set as an optional pack on the SD card or `/cache` |
| C7 | Reproducible and licensed | Versions and sha256 in `tools/rb-tools/versions.lock`; licenses collected into the output |

## Format profiles (4.19-safe)
| FS | Profile | Notes |
|---|---|---|
| ext4 | own `mke2fs.conf`: `has_journal,extent,huge_file,flex_bg,metadata_csum,64bit,dir_nlink,extra_isize` | **excludes** `orphan_file` (5.15+), `casefold` (5.2+), `stable_inodes` (5.5+) |
| f2fs | `-O extra_attr,inode_checksum,sb_checksum` (+`encrypt` when needed) | **excludes** `compression` (5.6+); casefold only if the kernel config has it |
| erofs | `-zlz4hc` or uncompressed, no new on-disk features | the 4.19 backport supports LZ4 only; excludes `ztailpacking`, `fragments`, `dedupe`, 48-bit |
| vfat / exfat / ntfs | defaults | in-kernel vfat/exfat; ntfs via ntfs-3g (FUSE) |

## Tool sets
**Phase 1 (core):**
- filesystems: e2fsprogs, f2fs-tools, erofs-utils, dosfstools, exfatprogs
- partitions and devices: util-linux (blkid, lsblk, sfdisk, fdisk, wipefs, losetup, mount, umount, findmnt, blkdiscard, partx), gptfdisk (sgdisk)
- archives and compression: zstd, xz, lz4, bzip2, libarchive (bsdtar, bsdcpio, bsdcat, bsdunzip)
- base: busybox
- boot: kexec-tools 2.0.32 (`kexec`), built without zlib/lzma: load an uncompressed `Image`
- network: iptables 1.8.13, legacy x_tables only (`xtables-legacy-multi`, called as `xtables-legacy-multi iptables|ip6tables ...`). Set `XTABLES_LOCKFILE` (default `/run/xtables.lock`; Android has no `/run`)

**Phase 2:** ntfs-3g/ntfsprogs, dropbear, wpa_supplicant + iw (for wireless adb), squashfs-tools, Android sparse (simg2img/img2simg), ddrescue, strace.

## Verification (tools/rb-tools/test-on-device.sh)
1. Push the tarball to the phone (rooted Android or TWRP), and run every binary with `--version` or `--help`.
2. For each format profile: create an image file → mkfs → `losetup` → mount with the **phone's kernel** → write a file and read it back → umount → fsck clean.
3. Archive round trips: tar/zstd/xz/lz4/zip, create and extract, compare hashes.
4. TWRP compatibility: TWRP's own invocations (format, wipe, repair, resize, backup/restore archive) run against our binaries; they are swapped in only if they pass.
5. The results file goes in the release notes. A tool that fails is not shipped.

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

## Decisions from the first on-device run (2026-12-14, santoni, kernel 4.19.325)
- `blkdiscard` comes from busybox; util-linux `findmnt` is not built (`--disable-all-programs` forces it off with no
  way back in; code reads `/proc/self/mountinfo` instead). `cfdisk` is skipped (needs ncurses).
- Android's `umount` also detaches the loop device behind a mount: re-attach an image before mounting it again.
- e2fsprogs 1.47's built-in ext4 default (with `orphan_file`, a *compat* feature) does mount on 4.19, because old
  kernels ignore compat features. The 4.19 profile stays anyway: older e2fsck on the phone or in other recoveries
  may refuse `orphan_file`, and RobustBoot images must work with every tool that might touch them.
- iptables (added 2026-12-14): rbd's adb block list needs a real firewall. adb clients redial a dropped network
  device about twice a second, so cutting connections from a poll loop let 2 of 5 retries in; a REJECT rule let
  0 of 10 in. Legacy x_tables, because 4.19 kernels have it built in and nftables would add libmnl + libnftnl.
