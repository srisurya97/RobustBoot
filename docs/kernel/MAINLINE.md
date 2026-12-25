# Linux 7.4 for RobustBoot

RobustBoot is released with official Linux **7.4** and our changes on top, since 0.6; Android's 4.19 is the second choice.
The kernel is in [RobustBoot-linux](https://github.com/srisurya97/RobustBoot-linux); which branch is for what:
docs/workflow/GIT-FLOW.md. How it began is in docs/history/MAINLINE-ANALYSIS.md.

| | |
|---|---|
| Source | branch and commit in `families/xiaomi/mi8937/kernel-mainline/source.env` |
| Kernel | `families/xiaomi/mi8937/kernel-mainline/build.sh`, in the Docker image of the Dockerfile there (Linux has Android's Binder only in Rust now) |
| Image | `tools/host/build.sh mainline`; with the other kernel `tools/host/build.sh 4.19` |

| Phone | State, 2026-12-25 |
|---|---|
| Redmi 4X (santoni) | everything RobustBoot offers works, tried on one phone |
| Redmi Note 5A Prime / Y1 (ugg) | a tester reported touch not working. 0.6.2 finds out which of the two touch chips is fitted; **not tried on that phone yet** |

What the whole phone can do on this kernel, beyond RobustBoot: docs/kernel/WORK-LIST.md.

## Rules
- **Both kernels, always.** No change goes to `main` before RobustBoot builds with 4.19 and with mainline and
  `tools/device/smoke.sh` passes on the phone with each. The 4.19 kernel has its own source, settings and build image.
- **Differences between kernels live in `core/scripts/rb-kernel.sh`** and nowhere else: one function per task, which looks at
  what the kernel offers and never at its version.
- **True to Linux**: its own drivers and ways first; a patch only for what it does not have. What is ours stays in files
  of its own (`msm8940.dtsi`, `pmi8950-charger.dtsi`), so that a new version has little to disagree with.
- **A newer kernel**: the steps are in docs/workflow/GIT-FLOW.md. Read again every place in f2fs and fscrypt that builds a bio
  ("What 7.4 changed for us" below), and run `tools/device/fs-crypt-test` with 4.19 in turns.

### One source, two kernels
`robustboot-mainline-7.4` holds everything for the Redmi 4X (and ugg): Linux 7.4, ours, and 133 patches of msm89x7-mainline (their
7.3 development branch, moved to 7.4). What is built decides the configuration:

| Kernel | Configuration | Device tree | State |
|---|---|---|---|
| RobustBoot's | `base.config` + `robustboot-mainline.config` here | `msm8940-xiaomi-santoni-robustboot` | released since 0.6 |
| a whole system's | `santoni_defconfig` + `pmos.config` + `santoni.config` in the kernel source | `msm8940-xiaomi-santoni[-<panel>]` | runs on santoni (`fastboot boot`); what works: docs/kernel/WORK-LIST.md |

### Speed, voltage and heat on 7.4 (solved on santoni, 2026-12-23)
- The CPUs' top speeds need 1.26 V and faster memory timing (Android's cpr- and mem-acc-regulator); the bootloader leaves 1.225 V and
  the nominal timing. `aoss-thermal` switches the phone off at 85 degrees; the CPUs slow down from 72.
- The first voltage driver froze santoni (a hung-task message in the log of the next start showed why): its `set_voltage_sel()` called
  `regulator_set_voltage()` on the supply under it, and cpufreq of the two CPU clusters (`sugov:0`, `sugov:1`) took the regulator
  locks in opposite orders: a deadlock. The kernel was alive, so the watchdog had no reason to restart it. A second mistake, found on
  the way: it had MSM8937's memory timing registers; MSM8940 has others (read from santoni's tree in the 4.19 kernel).
- The driver now (`qcom-msm8940-apc.c`): the regulator core moves the supply, the driver only the memory timing. The voltages come from
  each chip's fuses: 1.180 and 1.265 V on this phone (Android: 1.165 and 1.260), at most 1.35 for any chip. A restart from 4.19 can
  leave the turbo timing: it is accepted and set back to nominal; anything unknown is not touched. ugg has the same chip; not tried there.
- 106000 speed changes in five minutes, both clusters at once: no deadlock, no wrong result.
- All CPUs busy, one change at a time, from RAM:

| Kernel | Temperature | Checksums, wrong |
|---|---|---|
| cooling to 960/768 MHz only | stopped at 82 degrees after 16 minutes, still rising | not counted, none reported |
| + the 400 MHz step | 20 minutes, steady at 73 | 19913, 0 |
| + the voltage driver, up to 1.4 GHz | 20 minutes, steady at 79 | 23280, 0 |

- Tools for such trials: `smoke.sh`, then every CPU repeating one checksum, stopped at 82 degrees. A risky kernel
  gets a build of its own: `RB_TRIAL=<name>` with `kernel-mainline/build.sh` and `image.sh`.

### CPU deep sleep (2026-12-25, santoni)
CPUs and whole clusters go into power collapse (`psci_idle`). With the idle states alone santoni panicked after eleven minutes of
load, idle and hotplug: cpufreq changed the clock of a cluster that was in collapse, the RCG never took it ("RCG did not update
its configuration"), and after some twenty of these the cluster came back without a clock. `apcs-msm8916.c` now keeps one CPU
of the cluster at WFI for the length of a change, as Android's clock-cpu-8939 does. After that: 15 minutes of the same, 106126
checksums on eight CPUs, none wrong, no RCG error; five starts of another kernel by kexec. The gain in battery is **not measured**:
on the cable the charger's own changes are larger than the difference.

### Who wrote what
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

### What 7.4 changed for us
- **f2fs moves encrypted blocks another way** (through its meta cache, `f2fs_submit_cache_read()`/`_write()`), past the function that
  marked them for dm-default-key. The old patch builds, and would have encrypted moved blocks twice: files lost
  whenever f2fs tidies up. Marked there now; `fs-crypt-test`'s "moved while locked" is the check for it.
- `fs/crypto/inline_crypt.c` is gone (`block.c`), `blk_crypto_init_key()` has flags.
- Binder in C is gone: `ANDROID_BINDER_IPC_RUST`. Android's Keymaster stack runs on it unchanged.
- Every Qualcomm chip's pins, clocks and buses are on by default: build.sh turns off all but ours (23.5 -> 18.8 MiB).
- Taken from the msm89x7 fork: charger and fuel gauge drivers, the phones' trees, the CPU clocks. Not taken: display,
  sound, modem, camera.

## /data unlock
Works since 2026-12-23, written since 0.6.1. The isolated unlock module (`/rb/unlock`: a chroot with the installed Android's own
qseecomd, Keymaster and time_daemon) runs unchanged; the kernel side is ours, in the kernel branch:

| Piece | What it is |
|---|---|
| `drivers/firmware/qcom/qcom_qseecom_dev.c` (`QCOM_QSEECOM_DEV`) | `/dev/qseecom` and `/dev/ion`: nine of the 4.19 driver's 35 commands, those the unlock uses (recorded on 4.19). No loading of apps: the bootloader has loaded Keymaster |
| `drivers/md/dm-default-key.c` | Android's metadata encryption, for 7.1's `blk_crypto_submit_bio()` |
| `BIO_SKIP_DEFAULT_KEY` | the contents of encrypted files are not encrypted a second time: set by fscrypt and by f2fs for raw moves, copied to clones and to the software fallback's bios |
| configuration | SELinux, binder, f2fs with security labels, quota, verity, unicode as in 4.19 |

Found on the way:
- TrustZone answers -1 to a command it does not know. 4.19 calls that "not supported" and tries the older one; mainline
  calls it an I/O error. Without the older one no listener is registered, and Keymaster answers -8, then -24.
- With "whitelist" (feature 15, present here) commands go out as number 6 with an empty buffer table.
- RPMB needs the crypto engine's clocks: on as long as `/dev/qseecom` is open.
- A listener's buffer is never given back when TrustZone refuses to unregister it.

**Writing, on a scratch image (2026-12-23)**: `tools/device/fs-crypt-test`, a 300 MB f2fs on the SD card with Android's
layers and options (metadata encryption, fscrypt v2 with IV_INO_LBLK_64), random test keys. Turns: 4.19, 7.1, 4.19, 7.1,
4.19; each kernel checked all files of the one before, then changed them against a model in memory (writes, appends,
direct, mapped and atomic writes, truncates, holes, deletes, renames, links).

| Check | Result |
|---|---|
| files written by the other kernel, four hand-overs, both ways | all right (41, 46, 41 and 42 in the encrypted folder, as many in the plain one) |
| f2fs moving blocks, with the file key and without it (18 rounds on 7.1) | all right |
| power cut simulated on 7.1, recovered by 4.19 (twice), and the other way (once) | all fsynced data there |
| fsck.f2fs by 4.19 at the end | clean |
| marker text searched in the raw image | none; found behind the metadata key, as it should be |
| discards on 7.1, image in RAM | all right, no error, blocks given back |

Seen in 7.1's log: "checkpoint was blocked for ... ms" with a call trace is f2fs reporting a slow card, not a fault.
Since 0.6.1 an encrypted /data is opened read-write, as Android does. Proven on santoni, 2026-12-25, with LineageOS 24.0 (4.19) and
Linux 7.4 in turn (`tools/device/fs-crypt-test`): 7,900 operations with 0 bad files, Android's own 392 files unchanged, each reads what
the other wrote, moving blocks without the file keys, and a power cut simulated by the file system in the middle of writing, which
Android repaired at its start. `rb.unlock=ro` on the command line opens it for reading only.
