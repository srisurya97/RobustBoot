# Adding a device to RobustBoot

RobustBoot keeps **generic logic** and **device facts** apart:

| Generic: `core/`, `tools/`, `.github/` | Per device: `devices/<vendor>/<codename>/` |
|---|---|
| RBF backup/restore, write guard *logic*, pstore keeper, boot-image store | *which* partitions are protected or identity, linked sets |
| rb-tools (built per CPU target, not per phone) | the phone's CPU target (`RB_TOOLS_ARCH`, `RB_TOOLS_MARCH`) |
| kernel sync/build machinery, `core/kernel/robustboot-common.config` | kernel repo, commit, defconfig, fragments, `robustboot-device.config` |
| the TWRP CI workflow | TWRP branch, lunch target, `twrp/setup-trees.sh`, wrapper product |

**Rule:** generic code never names a device. If a script needs a fact about a phone, add a key to the profile
and read it from there. `tools/check-devices.sh` enforces this, and CI runs it on every push.

## Files of a device
| File | Purpose |
|---|---|
| `device.env` | the profile: plain `KEY=value` lines, no commands. Required keys: see `RB_REQUIRED_KEYS` in `tools/lib/device.sh` |
| `partitions.conf` | `protected`, `identity`, `backup-first`, `skip`, `linked` (one set per line) |
| `kernel/companions.list` | extra kernel source repos (`repo`) and links (`link`) |
| `kernel/robustboot-device.config` | device-only kernel options, applied last |
| `kernel/reference/` | configs taken from the phone, for `tools/kernel/run.sh <id> diff` |
| `twrp/setup-trees.sh` | clones the device's TWRP trees into the TWRP source tree, with any path fixups |
| `twrp/product/` | optional wrapper product copied to `TWRP_PRODUCT_PATH` |
| `NOTES.md` | measured facts and quirks, with dates |

## Steps
1. **Collect facts from the real phone first**: `getprop`, `/proc/cmdline`, `zcat /proc/config.gz`,
   `ls -l /dev/block/by-name`, `fastboot getvar all`, the boot image header. Never copy values from another device.
2. `cp -R devices/_template devices/<vendor>/<codename>` and fill in `device.env`, `partitions.conf` and `NOTES.md`.
   When unsure whether a partition is boot chain or TrustZone, mark it `protected`: that mistake is harmless.
3. `tools/check-devices.sh` must say `ALL OK`.
4. **Full backup** before anything else: `tools/host/rb-backup.sh <vendor>/<codename> <serial> <dir>`
   (it first verifies the phone matches `DEVICE_MATCH` and `DEVICE_REQUIRED_PARTS`). Keep it off git.
5. rb-tools: build for the device's CPU target (an existing tarball works if `RB_TOOLS_ARCH`/`RB_TOOLS_MARCH`
   match), then `tools/rb-tools/test-on-device.sh <id> <serial> <tarball>`.
6. Kernel (optional): `tools/kernel/run.sh <id> sync`, then `build rom`, then `diff rom`. The ROM profile must
   reproduce the phone's config (zero differences) **before** `build robustboot` is trusted.
7. TWRP: run the `build-twrp` workflow with `device=<vendor>/<codename>`. RAM-test with `fastboot boot`, never flash first.

## Changing the framework
- New generic behaviour goes in `core/` or `tools/`; if it needs a per-device fact, add a profile key with a safe
  default, document it in `devices/_template/device.env`, and add it to every existing device.
- A refactor must not change outputs: rebuild an existing device and compare (e.g. the kernel `.config`s must be identical).
