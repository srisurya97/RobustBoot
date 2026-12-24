# Unlocking /data: what it needs, and which /data can be unlocked

Status (2026-12-19): RobustBoot 0.2.1 unlocks with TWRP's decryption. The 0.3.0 base (no TWRP) does not unlock yet:
`rb-do.sh unlock-data` says so. This file is the analysis for the new unlock module; parts marked **to verify** need
a test on santoni first.

## How LineageOS 22.2 encrypts /data on the Mi8937 family
From the ROM's fstab (`families/xiaomi/mi8937/rootfs/system/etc/recovery.fstab`):
`fileencryption=aes-256-xts:aes-256-cts:v2+inlinecrypt_optimized`,
`metadata_encryption=aes-256-xts`, `keydirectory=/metadata/vold/metadata_encryption`; /metadata is the **oem**
partition (multi-boot: the item's own, e.g. md2 for data2).

- **Metadata encryption**: the whole partition behind a dm-default-key mapping; its key is a wrapped key in /metadata.
- **File-based encryption (FBE) v2**: per-user keys. DE (device encrypted) keys are wrapped by Keymaster only; CE
  (credential encrypted) keys also need the screen lock (PIN, pattern, password).

## Where the keys are
| Piece | Where | Bound to |
|---|---|---|
| wrapped key files (`keymaster_key_blob`, `encrypted_key`, `secdiscardable`) | /metadata, /data/unencrypted, /data/misc/vold/user_keys | that /data |
| Keymaster, which unwraps them with a key derived from the chip | TrustZone; its app is the `keymaster` firmware partition | the phone |
| the PIN check (Gatekeeper) and the synthetic password data | TrustZone; /data/system_de/0/spblob, the keystore2 database | that /data |
| the driver stack: qseecomd, keymaster and gatekeeper services | the installed OS's **vendor** | nothing: any compatible one works |

The OS's system partition holds no key. The key file format is AOSP vold's, the same in every AOSP-based ROM.
Proof on santoni: TWRP (another boot image, another build) unlocks LineageOS's /data.

## Which /data can be unlocked
| Case | Unlock | Why |
|---|---|---|
| dirty flash, same ROM, newer build | yes | the new OS upgrades the key files to its patch level at first start |
| same OS reflashed (system wiped; data and /metadata kept) | yes | no key is on system |
| another AOSP ROM on the same data | crypto: usually yes | same TrustZone, same format (a clean flash is asked for other reasons) |
| an older build (earlier security patch than the last that ran) | the OS: **no**; a recovery: yes | rollback protection: Keymaster refuses keys marked with a newer patch level |
| /metadata (oem, md2...) wiped | **never** | the metadata key is gone |
| bootloader relocked, other keymaster firmware | probably not | root of trust or TrustZone app changed |
| another phone | never | chip key |
| Sailfish, Ubuntu Touch, postmarketOS | n/a | no Android encryption; own partitions |

Multi-boot: both LineageOS items share TrustZone, so one driver stack unlocks both; each /data must be opened with
**its own** /metadata (data with oem, data2 with md2).

## The plan for RobustBoot's unlock module
1. **Driver stack from the phone, at run time**: qseecomd, the keymaster 3.0 and gatekeeper services, their
   libraries, from an installed LineageOS item's vendor (any item: they share TrustZone). Mounted read-only, run in a
   private tree under /tmp. Nothing proprietary is shipped in RobustBoot.
2. **Patch level**: tell Keymaster a far-future OS version and patch level (as TWRP does). Then a key file from any
   build is "requires upgrade", never "rollback"; the upgraded key is used **in RAM only** and never written back
   (written back, the real OS would see a newer patch level than its own and refuse it).
3. **One Keymaster setting per power cycle** (to verify): Qualcomm's Keymaster takes the OS version and patch level
   once until restart. So after an unlock no system may start by kexec: it would find Keymaster still set to the
   unlock's values and could upgrade its keys to them, then fail at its next real start. Done already:
   `op_unlock_data` writes `/tmp/rb-keymaster-used`; while it exists `rb-kexec-boot.sh` restarts
   RobustBoot first and starts the system from that fresh start.
4. **Metadata key**: unwrap the key in `<metadata>/vold/metadata_encryption/key`, set up dm-default-key over the
   data partition (same cipher and sector size as the ROM), then mount.
5. **DE keys**: unwrap and install with the fscrypt ioctls (`FS_IOC_ADD_ENCRYPTION_KEY`, v2 policies). That already
   shows file names under /data/data, /data/system_de; enough for adb and backups of non-user data.
6. **CE keys (PIN)**: the hard part, Android-version dependent: the synthetic password scheme (scrypt of the PIN,
   Gatekeeper verify, the SP blob in system_de, keystore2 database for its key). Start with "no PIN" phones, then
   PIN for Android 15 (LineageOS 22.2) only.
7. Never write to /data, /metadata or the keystore while unlocking; mount /data read-write only after.

## Open questions (next analysis)
- Does santoni's Keymaster really keep the first configure() per power cycle? Test: unlock, then read the patch
  level a kexec'd LineageOS reports to its keystore (no key writes; test on the data2 item first).
- Which TWRP patch level did 0.2.1 report? (If it was real, not far-future: an older ROM build could not be opened.)
- Is the far-future trick safe with `checkpoint=fs` (f2fs checkpointing after an OTA)? Mount must not commit a
  pending checkpoint.
- Is the keymaster service from vendor runnable without Android's servicemanager / hwservicemanager? (Likely needs
  a minimal hwservicemanager; or talk to the QSEE app directly through /dev/qseecom, as TWRP's keymaster 3 path does.)

## Packaging: the frozen decrypt module (/rb/unlock)

The decrypt step ships as a **self-contained, version-pinned module** at `/rb/unlock`, deliberately isolated from the
`rb-tools` binaries (`/rb/bin/*`) so that rebuilding/replacing those — which happens continuously — can never change
or break decryption.

Contents (installed by `tools/host/make-image.sh`, section 3b):
- `busybox` — a **separate frozen copy** of the rb-tools busybox. A distinct file, so a later replacement of
  `/rb/bin/busybox` leaves it untouched. Pinned by `core/unlock/busybox.sha256`: if the rb-tools busybox differs at
  build time the build **fails**, forcing a conscious re-validation of decryption against the new busybox and a
  re-pin. Never updated as a side effect of rb-tools churn.
- `bin/<applet>` — a busybox-applet symlink per command the bring-up runs (`mount`, `dd`, `grep`, …), all pointing at
  the frozen `busybox`. `rb-unlock-env.sh` puts `/rb/unlock/bin` first on `PATH`, so even bare commands resolve to the
  frozen busybox, not the rb-tools one.
- `rb-props-shim.so` — the chroot's property-service substitute (LD_PRELOADed into qseecomd + the keymaster service).
  It is required: without it chroot processes cannot set properties at all (recovery has no property-service socket,
  and the bionic old-protocol direct write fails), so the stock stack cannot come up. It is RobustBoot's own tool, not
  an rb-tools binary.
- `rb-dmkey` — maps userdata with the unwrapped key (dm-default-key, the parameters vold uses). The key goes from a
  tmpfs file to the kernel and is never printed.
- `rb-km`, `rb-ks` — the keymaster/keystore2 clients (NDK/bionic builds from `core/unlock/*.cpp`).
- `rb-unlock-env.sh` — the bring-up. Self-locating (`$UNLOCK`), uses only `/rb/unlock/*`, and **self-verifies**
  `manifest.sha256` at start (`verify`), refusing to run if any frozen file has drifted.
- `VERSION`, `manifest.sha256` — the module version and a sha256 of every frozen file, generated at build.

Dependency audit (live, from `/proc/<keymaster-service>/maps`): the only non-OS file mapped into the decrypt crypto
process is `rb-props-shim.so`; every other library (linker, libc, libcrypto, the keymaster HAL impl, the vendor TA
module, keystore2) is the installed OS's own. No rb-tools binary is linked into the crypto path. Orchestration now
uses the module's frozen busybox, so the whole flow is independent of rb-tools updates.

## Status (2026-12-22, santoni, Android 17 GSI on keymaster 3.0)

`rb-unlock-env.sh mount` (the Unlock button, and recovery's start) unwraps the metadata key, maps userdata, mounts /data
read-write and installs the file keys. A user with a screen lock: `unlock-user`
(Storage, Enter PIN). **Not done**: a Weaver security chip, other users than 0 in the UI, and a second Android's /data (`data2` with `md2`).

**File keys** (fscrypt v2; `unlock_files`):
1. System DE: `/data/unencrypted/key`, wrapped like the metadata key. Its identifier must equal `/data/unencrypted/ref`.
2. User DE: `/data/misc/vold/user_keys/de/<user>`, the same way.
3. User CE, no screen lock: `sp-handle` in locksettings.db names the protector; `rb-km gcm` opens the outer layer of
   `/data/system_de/<user>/spblob/<id>.spblob` with keystore2's key `synthetic_password_<id>`; `rb-sp` does the rest with
   the OS's libcrypto and opens `user_keys/ce/<user>/current`. Its identifier must equal the policy of `/data/media/<user>`.
4. User CE, with a screen lock: `rb-sp stretch` makes scrypt(credential) with the salt in `<id>.pwd`; `rb-gk` gives its
   hash to the vendor's Gatekeeper module (uid 100000 + user), which counts wrong tries and answers with an auth token;
   Keymaster wants that token for keystore2's key; the rest is as in 3 with the stretched credential in place of
   "default-password". A pattern is its dots as the digits 1 to 9. It is drawn on nine dots, as on
   Android's lock screen (rb-ui sends the digits). The credential goes through `/tmp/.rb-cred` (root
   only, deleted before use) and stdin, never a command line or a log. PIN, pattern and password
   tested on santoni (LineageOS 24, 2026-12-24).

**`/dev/block/bootdevice` must be a symlink.** Qualcomm's librpmb (inside qseecomd) finds the eMMC with
`readlink("/dev/block/bootdevice")`; Android's init links it to `/dev/block/platform/<androidboot.boot_devices>`. When
it is a plain directory, `qseecomd.log` has `[E rpmb] Unable to read boot device (error no: 22)`, TrustZone has no RPMB,
the first Keymaster call answers -8 (INCOMPATIBLE_BLOCK_MODE) and every later one -24 until the next restart.
`rb-unlock-env.sh` makes the link before it starts qseecomd.

What does not matter here (each tested on a fresh start): the kernel, the OS version in the boot image header, the
Linux clock, and a writable persist (it is mounted read-only). Keymaster's version is below 2.15, so the vendor module
sends it a constant "set version" and never the OS version or patch level.

Only the first Keymaster call after a restart says anything: after a failed one, restart before testing again.

## Files of a deleted system (2026-12-24)
The unlock needs the installed Android's own Keymaster stack: once that system is deleted, nothing can unwrap the keys of
its /data any more. So "Delete a system" can keep them (**Keep your files**, `rb-do.sh delete-item <id> free keep`,
`core/scripts/rb-saved.sh`):

- The unlock leaves what it gave the kernel in `/tmp/.rb-keys/<partition>` (RAM, root only): the metadata key, each file key,
  the mount options. Locked files (a PIN not entered) have no key there: the screen says so, and the delete refuses.
- Before anything is deleted they are copied to `/cache/robustboot/open/<partition>` (root only), read back, and the key of
  `media/0` must be among them.
- At every start, from recovery and from boot, the partition is mapped and mounted with them: no Keymaster, no PIN, about a second.
- Nothing is decrypted on the disk, but **whoever holds the phone can read these files**; the screen says it. An image
  backup of `cache` holds the keys too.
- They go when the partition is formatted, or once a new system's /data opens the usual way.
- 4.19 also removes the deleted system's apps and settings; 7.4 opens an encrypted /data read-only, so they stay.

Seen on santoni with LineageOS 24: 7.4 without a lock, 4.19 with a PIN; restarts, a power cut, a new system installed over it.
