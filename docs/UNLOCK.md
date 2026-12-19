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
   `op_unlock_data` writes `/tmp/rb-keymaster-used`; `rb-kexec-boot.sh` refuses and the start screen takes the
   restart path while it exists.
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
