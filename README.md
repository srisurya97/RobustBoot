# RobustBoot

An enhanced recovery for the **Xiaomi Redmi 4X (`santoni`)**, running the Mi-Thorium unified
**Mi8937 / kernel 4.19** builds (LineageOS 22.2). It's the safety net for the redmi4x-newlife
project, which will port Sailfish OS later.

It's based on TWRP 3.7.1 (twrp-12.1), using the Mi-Thorium `twrp_device_xiaomi_mi8937` (`k4.19`) tree.

## Planned features
- A kernel rebuilt from the same source as the ROM (4.19.325), with the Pronto Wi-Fi driver built in
- **Wireless adb** with key authentication, plus USB networking with ssh
- A **firmware write guard**: the boot chain (`sbl1`, `tz`, `aboot`, ...) is read-only
- `robustboot backup|restore`: EFS, persist, oem, devinfo, boot, recovery, super, all with sha256 manifests
- A pstore keeper that saves the previous boot's kernel log
- A boot-image store: keep several `boot.img`s and install one before rebooting
- A data-mode switch: LineageOS (f2fs with encryption) or Sailfish (ext4, unencrypted)
- Retrofit-super tools (`system` + `cust`)

## How it's developed
RobustBoot is first tested from RAM (`fastboot boot`), then run from the **boot** partition while the
stock TWRP stays untouched in **recovery**. Once it's stable it's promoted to the recovery partition.
See [docs/PLAN.md](docs/PLAN.md).

## Layout
- `docs/`: the plan and notes
- `configs/reference/`: kernel configs taken from the phone (ROM and current TWRP), used for comparison
- `configs/` (to come): RobustBoot kernel config fragments
- `.github/workflows/` (to come): GitHub Actions builds

## Credits
TeamWin (TWRP), Mi-Thorium / 0xCAFEBABE (Mi8937 device, kernel and TWRP trees), LineageOS.
TWRP is licensed under Apache-2.0 / GPL-3.0, and the kernel under GPL-2.0.
