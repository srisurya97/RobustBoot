# Contributing to RobustBoot

Thanks for helping. RobustBoot writes to phones' partitions, so a few rules matter more than usual.

## Safety rules
- Generic code (`core/`, `tools/`) never names a device. A fact about a phone goes into its profile
  (`devices/` or `families/`, docs/workflow/PORTING.md). `tools/check-devices.sh` must say `ALL OK` (CI runs it).
- New profiles start with `DEVICE_STATUS=unverified`: RobustBoot then refuses every partition write on that phone.
  It becomes `verified` only after a real phone confirmed the facts (`tools/device/collect-facts.sh`) and a RAM test.
- When unsure whether a partition is boot chain or TrustZone, mark it `protected`. Partitions with the phone's
  identity (modem data, persist...) are `identity`: backed up first, never wiped.
- Test risky images from RAM first (`fastboot boot`), never flash them first.

## What never goes into git
Backups, partition dumps, `device-info/`, logs from a phone (serial numbers, IMEIs, MAC addresses, Wi-Fi
passwords), and proprietary vendor files (firmware, Keymaster, blobs from a ROM). `.gitignore` blocks the usual
file types; check `git diff --cached` anyway. RobustBoot borrows proprietary parts from the phone at run time,
it never ships them.

## Building
| What | How |
|---|---|
| kernel | `tools/kernel/run.sh <vendor/codename> sync`, then `build robustboot` (Docker; one kernel per family) |
| rb-tools | `tools/rb-tools/build.sh` in its container (docs/workflow/RB-TOOLS.md) |
| RobustUI + previews | `tools/ui/preview.sh <vendor/codename> <backup dir>` (PNGs of every screen) |
| image | `tools/host/make-image.sh <vendor/codename> <Image.gz-dtb> <rb-ui> <model.txt> <out.img>`; a whole family: `<vendor/family>` and the preview directory instead of `<model.txt>` |

## Changes
- Which branch, and how it is merged: [docs/workflow/GIT-FLOW.md](docs/workflow/GIT-FLOW.md). Work goes on `robustboot-mainline-<ver>`,
  never on `main`.
- A document that a change makes untrue is corrected in the same change ([docs/README.md](docs/README.md)).
- A refactor must not change outputs: compare the kernel `.config` and the preview PNGs before and after.
- A new screen goes in `core/rb-ui/src/screens/NN-name.c` and one `#include` line in `ui.c`.
- After a change to an operation (`core/scripts/`): `tools/sim/run.sh <image> <vendor/codename>` must say 0 failed.
- Every button does the real thing: no placeholder actions in the UI.
- Commit messages say what changed and why; mention which phone it was tested on, and how.
