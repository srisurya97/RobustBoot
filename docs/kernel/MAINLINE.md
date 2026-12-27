# RobustBoot's kernel: Linux 7.4

RobustBoot is released with official Linux **7.4** and our changes on top, since 0.6. The kernel is in
[RobustBoot-linux](https://github.com/srisurya97/RobustBoot-linux). What a whole system can use of the phone on it (graphics, sound,
cameras, modem) is that repository's subject: [its state](https://github.com/srisurya97/RobustBoot-linux/blob/robustboot-mainline/tools/testing/santoni/STATE.md).

| | |
|---|---|
| Source | branch and commit in `families/xiaomi/mi8937/kernel-mainline/source.env` |
| Configuration | `base.config` and `robustboot-mainline.config` beside it: RobustBoot's own, small |
| Build | `families/xiaomi/mi8937/kernel-mainline/build.sh`, in the Docker image of the Dockerfile there (Android's Binder is written in Rust now) |
| Image | `tools/host/build.sh mainline` |

| Phone | State, 0.7.2 |
|---|---|
| Redmi 4X (santoni) | everything RobustBoot offers works, tried on one phone |
| Redmi Note 5A Prime / Y1 (ugg) | works up to 0.7.1 (tester); 0.7.2 not tried yet |

**The older kernel, Android's 4.19** (`tools/kernel/`, `families/xiaomi/mi8937/kernel/`), is not developed any more. An image with it can still be
built and is released when somebody needs it; the family's other phones (msm89x7) start only with that one.

## Rules
- **RobustBoot's kernel stays small** and draws on the picture the bootloader left. The display's own driver, the modem, cameras and sound belong to the
  systems RobustBoot starts, and to their kernel.
- **Differences between kernels live in `core/scripts/rb-kernel.sh`** and nowhere else: one function per task, which looks at
  what the kernel offers and never at its version. So the same scripts run on both.
- **True to Linux**: its own drivers and ways first; a patch only for what it does not have. What is ours stays in files
  of its own, so that a new version has little to disagree with.
- **A newer kernel**: the steps are in docs/workflow/GIT-FLOW.md. Read again every place in f2fs and fscrypt that builds a bio
  (below), and run `tools/device/fs-crypt-test`: that code guards people's files.
- **A risky kernel** gets a build of its own: `RB_TRIAL=<name>` with `kernel-mainline/build.sh` and `image.sh`, started with `fastboot boot`.

## What 7.4 changed for us
- **f2fs moves encrypted blocks another way** (through its meta cache, `f2fs_submit_cache_read()`/`_write()`), past the function that
  marked them for dm-default-key. The old patch builds, and would have encrypted moved blocks twice: files lost
  whenever f2fs tidies up. Marked there now; `fs-crypt-test`'s "moved while locked" is the check for it.
- `fs/crypto/inline_crypt.c` is gone (`block.c`), `blk_crypto_init_key()` has flags.
- Binder in C is gone: `ANDROID_BINDER_IPC_RUST`. Android's Keymaster stack runs on it unchanged.
- Every Qualcomm chip's pins, clocks and buses are on by default: build.sh turns off all but ours (23.5 -> 18.8 MiB).

## /data unlock: the kernel's side
How the unlock works is in docs/design/UNLOCK.md. It needs from the kernel:

| Piece | What it is |
|---|---|
| `drivers/firmware/qcom/qcom_qseecom_dev.c` (`QCOM_QSEECOM_DEV`) | `/dev/qseecom` and `/dev/ion`: nine of the 4.19 driver's 35 commands, those the unlock uses. No loading of apps: the bootloader has loaded Keymaster |
| `drivers/md/dm-default-key.c` | Android's metadata encryption, on `blk_crypto_submit_bio()` |
| `BIO_SKIP_DEFAULT_KEY` | the contents of encrypted files are not encrypted a second time: set by fscrypt and by f2fs for raw moves, copied to clones and to the software fallback's bios |
| configuration | SELinux, binder, f2fs with security labels, quota, verity, unicode as in 4.19 |

What TrustZone expects, found on the way:
- It answers -1 to a command it does not know. 4.19 calls that "not supported" and tries the older one; mainline
  calls it an I/O error. Without the older one no listener is registered, and Keymaster answers -8, then -24.
- With "whitelist" (feature 15, present here) commands go out as number 6 with an empty buffer table.
- RPMB needs the crypto engine's clocks: on as long as `/dev/qseecom` is open.
- A listener's buffer is never given back when TrustZone refuses to unregister it.

**Writing is proven** with `tools/device/fs-crypt-test`, which changes files against a model in memory and lets two kernels check each other:

| Tried on santoni | Result |
|---|---|
| a scratch f2fs with Android's layers, 4.19 and mainline in turns (2026-12-23) | four hand-overs, blocks moved with and without the file key, power cuts simulated on both sides, fsck: all right |
| the phone's own /data, LineageOS 24 (4.19) and 7.4 in turns (2026-12-25) | 7,900 operations, 0 bad files; Android's own 392 files unchanged; a simulated power cut repaired by Android at its start |

`rb.unlock=ro` on the command line opens /data for reading only. "checkpoint was blocked for ... ms" in the log is f2fs reporting a slow card, not a fault.

## Speed against 4.19
`tools/device/bench-io.sh` on santoni, 2026-12-24, all cores at full speed, the middle of three runs. Measured before 0.6 and not again since.

| | 4.19 | 7.4 |
|---|---|---|
| eMMC, read / written through ext4 and synced | 186 / 75 MB/s | 208 / 83 MB/s |
| SD card, read (the card is the limit) | 22 MB/s | 22 MB/s |
| 1500 small files read / made | 460 / 360 ms | 420 / 440 ms |
| a file already in memory, read | 1044 MB/s | 1422 MB/s |
| memory cleared for a program | 4357 MB/s | 3413 MB/s |
| 300 programs started | 150 ms | 110 ms |
| gzip on all 8 cores | 23 MB/s | 19 MB/s |
| memory left for use | 2398 MB | 2534 MB |

208 MB/s is the limit below the file system (chip, bus or driver): a direct read, more read-ahead and four readers at once give no more.
On both kernels the slowest part had been RobustBoot's own checks with busybox's SHA-256, 35 MB/s; `core/rb-sha256` does 476 to 625.

## Open
- Small files are made 22 % slower and memory is cleared 22 % slower than on 4.19: cause not known.
- gzip on all cores slows down run by run: probably heat, not proven.
- "a53mux: RCG did not update its configuration" in the kept log when a system is started from 7.4.

## Who wrote what
The Credits screen names the projects; the people behind the parts we carry, each also named in the file or its commit:

| Part | By |
|---|---|
| Linux | Linus Torvalds and the Linux developers |
| `msm8940.dtsi`, santoni's and ugg's trees | Dang Huynh, Barnabas Czeman (msm89x7-mainline) |
| charger (`qcom-smbchg`), PMIC register helpers | Yassine Oudjana, Alejandro Tafalla, Vladimir Lypak, Barnabas Czeman |
| fuel gauge (`pmi8994_fg`) | Casey Connolly, Joel Selvaraj, Yassine Oudjana, Barnabas Czeman |
| dummy USB extcon | Minecrell |
| `dm-default-key` | Paul Lawrence, Paul Crowley, Eric Biggers (Google) |
| clock fixes, watchdog at start, `/dev/qseecom`, f2fs marking | RobustBoot |
