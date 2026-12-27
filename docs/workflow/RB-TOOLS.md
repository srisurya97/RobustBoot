# rb-tools: RobustBoot's static userspace toolset

Up-to-date tools from upstream sources, built **static** for aarch64. They depend on nothing on the phone, so they work the same in
RobustBoot and in a rooted Android. They were proven on the older of our kernels, 4.19 (2026-12-14), and are in every image since; with Linux 7.4
the simulator and the phone use them daily.

## Compatibility rules
| # | Rule | Why |
|---|---|---|
| C1 | `-march=armv8-a` (generic ARMv8.0) | Cortex-A53 in the Snapdragon 435; no ARMv8.1+ instructions (LSE atomics and so on) |
| C2 | Fully static, musl libc (Alpine) | No dependency on a system's C library or linker; the same binary everywhere |
| C3 | Must run on **kernel 4.19** | Tools may try newer syscalls (`openat2`, `clone3`, `fsopen`/new mount API, `io_uring`, `close_range`). Every tool is run on the phone; a tool that fails without a fallback is patched, configured differently or pinned to an older version |
| C4 | **Format profiles for 4.19** | New `mkfs` defaults can create filesystems 4.19 can't mount. RobustBoot formats only with the profiles below, and each profile is proven by mkfs → mount on the phone → write/read → fsck |
| C5 | Installed in `/rb/bin`; Android's names for them (`/system/bin/{mke2fs,e2fsck,resize2fs,make_f2fs,fsck.f2fs,sgdisk,...}`) are links to these |
| C6 | Size budget | A few MB, compressed: only what a screen or a script uses |
| C7 | Reproducible and licensed | Versions and sha256 in `tools/rb-tools/versions.lock`; licenses collected into the output |

## Format profiles (4.19-safe)
| FS | Profile | Notes |
|---|---|---|
| ext4 | own `mke2fs.conf`: `has_journal,extent,huge_file,flex_bg,metadata_csum,64bit,dir_nlink,extra_isize` | **excludes** `orphan_file` (5.15+), `casefold` (5.2+), `stable_inodes` (5.5+) |
| f2fs | `-O extra_attr,inode_checksum,sb_checksum` (+`encrypt` when needed) | **excludes** `compression` (5.6+); casefold only if the kernel config has it |
| erofs | `-zlz4hc` or uncompressed, no new on-disk features | the 4.19 backport supports LZ4 only; excludes `ztailpacking`, `fragments`, `dedupe`, 48-bit |
| vfat / exfat / ntfs | defaults | all in the kernel (NTFS: `ntfs3` in Linux 7.4, written; read only on 4.19) |

## What is in it
Versions, sources and checksums: `tools/rb-tools/versions.lock`.
- filesystems: e2fsprogs, f2fs-tools, erofs-utils, dosfstools, exfatprogs
- partitions and devices: util-linux (blkid, lsblk, sfdisk, fdisk, wipefs, losetup, mount, umount, findmnt, blkdiscard, partx), gptfdisk (sgdisk)
- archives and compression: zstd, xz, lz4, bzip2, libarchive (bsdtar, bsdcpio, bsdcat, bsdunzip)
- base: busybox
- boot: kexec-tools (`kexec`), built without zlib/lzma: load an uncompressed `Image`
- signatures: gnupg 1 (UBports' downloads, plugins)
- computer: adbd (Ubuntu's and Buildroot's patches, and ours in `tools/rb-tools/patches/adbd`)
- network: wpa_supplicant; iptables, legacy x_tables only (`xtables-legacy-multi`, called as `xtables-legacy-multi iptables|ip6tables ...`). Set `XTABLES_LOCKFILE` (default `/run/xtables.lock`; Android has no `/run`)

RobustBoot's own small tools (`core/rb-*`) are built beside them: SHA-256, Android sparse images, super partitions, device trees.

## Verification (tools/rb-tools/test-on-device.sh)
1. Push the tarball to the phone (rooted Android), and run every binary with `--version` or `--help`.
2. For each format profile: create an image file → mkfs → `losetup` → mount with the **phone's kernel** → write a file and read it back → umount → fsck clean.
3. Archive round trips: tar/zstd/xz/lz4/zip, create and extract, compare hashes.
4. The command lines recoveries and zip installers use (format, repair, resize): run against our binaries.
5. A tool that fails is not shipped.

## Decisions from the first run on a phone (2026-12-14, santoni, kernel 4.19.325)
- `blkdiscard` comes from busybox; util-linux `findmnt` is not built (`--disable-all-programs` forces it off with no
  way back in; code reads `/proc/self/mountinfo` instead). `cfdisk` is skipped (needs ncurses).
- Android's `umount` also detaches the loop device behind a mount: re-attach an image before mounting it again.
- e2fsprogs 1.47's built-in ext4 default (with `orphan_file`, a *compat* feature) does mount on 4.19, because old
  kernels ignore compat features. The 4.19 profile stays anyway: older e2fsck on the phone or in other recoveries
  may refuse `orphan_file`, and RobustBoot images must work with every tool that might touch them.
- iptables: the ADB screen's block list needs a real firewall. adb clients redial a dropped network
  device about twice a second, so cutting connections from a poll loop let 2 of 5 retries in; a REJECT rule let
  0 of 10 in. Legacy x_tables, because 4.19 kernels have it built in and nftables would add libmnl + libnftnl.
