# RobustBoot

A hard-to-brick recovery and multi-boot manager for phones. RobustBoot is its own system (its own kernel build,
busybox init, adbd and the RobustUI screens), not a TWRP theme, and it is **device-agnostic by design**:
everything generic lives in `core/` and `tools/`, phones that share a kernel tree share a folder under
`families/`, and each phone's own facts are one folder under `devices/<vendor>/<codename>/`.

| Device | Status |
|---|---|
| Xiaomi Redmi 4X (`xiaomi/santoni`), family `xiaomi/mi8937`, kernel 4.19 | verified |
| Xiaomi Redmi Note 5A Prime (`xiaomi/ugg`), family `xiaomi/mi8937` | draft, being tested (partition writes refused) |

## Planned features
- A kernel rebuilt from the same source as the ROM, with recovery extras (e.g. Wi-Fi kept in)
- **Wireless adb** with key authentication, plus USB networking with ssh
- A **firmware write guard**: each device's boot chain (its `protected` partitions) is read-only
- `robustboot backup|restore`: raw GPT partitions in an OS-agnostic format (RBF v1), sha256-verified
- A pstore keeper, a boot-image store, a data-mode switch, dynamic-partition (super) tools
- rb-tools: current upstream filesystem, archive and partition tools, static, tested on each device's kernel

## How it's developed
Each image is first tested from RAM (`fastboot boot`) when it is risky, then written to the recovery partition
with a read-back check.
See [docs/PLAN.md](docs/PLAN.md); to add a phone, see [docs/PORTING.md](docs/PORTING.md).

## Layout
| Path | What |
|---|---|
| `core/` | generic parts: `init/` (busybox init), `scripts/` (rb-do operations, Wi-Fi, launch), `rb-ui/` (screens), C tools (`rb-lp`, `rb-props`, `rb-reboot`, `rb-f2fs`), `kernel/robustboot-common.config` |
| `families/<vendor>/<family>/` | what phones of one kernel tree share: `family.env`, `kernel/`, `rootfs/`, `wifi/` |
| `devices/<vendor>/<codename>/` | one phone: `device.env` (profile), `partitions.conf` (policy), `NOTES.md`, optional overrides |
| `devices/_template/` | starting point for a new phone |
| `tools/lib/device.sh` | the profile API every tool uses (load, validate, partition classes, phone verification) |
| `tools/host/rb-backup.sh` | RBF backup over adb: `rb-backup.sh <vendor/codename> <serial> <dir>` |
| `tools/kernel/run.sh` | kernel `sync` / `build rom|robustboot` / `diff` for a device (one kernel per family) |
| `tools/host/make-image.sh` | builds a device's RobustBoot image |
| `tools/device/collect-facts.sh` | read-only facts from a phone, for a new profile |
| `tools/rb-tools/` | static upstream tools per CPU target, and the on-device test |
| `tools/check-devices.sh` | framework checks (also run by CI on every push) |
| `.github/workflows/` | `check` |
| `docs/` | plan, porting guide, backup format, rb-tools rules |

## Credits
Mi-Thorium / 0xCAFEBABE (Mi8937 kernel and device trees), LineageOS, BusyBox, LVGL, the Android adbd (Ubuntu and
Buildroot patches), TeamWin (TWRP, which RobustBoot was first built on). The kernel and BusyBox are GPL-2.0.
