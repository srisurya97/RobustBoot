# RobustBoot

An enhanced, hard-to-brick recovery for Android phones, built on official TWRP. RobustBoot is
**device-agnostic by design**: everything generic lives in `core/` and `tools/`, and each phone is one folder
under `devices/<vendor>/<codename>/`.

| Device | Status |
|---|---|
| Xiaomi Redmi 4X (`xiaomi/santoni`), Mi8937, kernel 4.19 | first device, in development |

## Planned features
- A kernel rebuilt from the same source as the ROM, with recovery extras (e.g. Wi-Fi kept in)
- **Wireless adb** with key authentication, plus USB networking with ssh
- A **firmware write guard**: each device's boot chain (its `protected` partitions) is read-only
- `robustboot backup|restore`: raw GPT partitions in an OS-agnostic format (RBF v1), sha256-verified
- A pstore keeper, a boot-image store, a data-mode switch, dynamic-partition (super) tools
- rb-tools: current upstream filesystem, archive and partition tools, static, tested on each device's kernel

## How it's developed
Each image is first tested from RAM (`fastboot boot`), then run from the **boot** partition while the
existing TWRP stays untouched in **recovery**. Once it's stable it's promoted to the recovery partition.
See [docs/PLAN.md](docs/PLAN.md); to add a phone, see [docs/PORTING.md](docs/PORTING.md).

## Layout
| Path | What |
|---|---|
| `core/` | generic RobustBoot parts (e.g. `core/kernel/robustboot-common.config`) |
| `devices/<vendor>/<codename>/` | one phone: `device.env` (profile), `partitions.conf` (policy), `kernel/`, `twrp/`, `NOTES.md` |
| `devices/_template/` | starting point for a new phone |
| `tools/lib/device.sh` | the profile API every tool uses (load, validate, partition classes, phone verification) |
| `tools/host/rb-backup.sh` | RBF backup over adb: `rb-backup.sh <vendor/codename> <serial> <dir>` |
| `tools/kernel/run.sh` | kernel `sync` / `build rom|robustboot` / `diff` for a device |
| `tools/rb-tools/` | static upstream tools per CPU target, and the on-device test |
| `tools/check-devices.sh` | framework checks (also run by CI on every push) |
| `.github/workflows/` | `build-twrp` (input: device), `check` |
| `docs/` | plan, porting guide, backup format, rb-tools rules |

## Credits
TeamWin (TWRP), Mi-Thorium / 0xCAFEBABE (Mi8937 device, kernel and TWRP trees), LineageOS.
TWRP is licensed under Apache-2.0 / GPL-3.0, and the kernel under GPL-2.0.
