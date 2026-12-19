# Xiaomi Redmi Note 5A Prime / Y1 (ugg)
**Draft from public sources, 2026-12-16. Nothing here is measured on a real phone yet** (no ugg at hand; testers
from the community run `tools/device/collect-facts.sh` and a RAM-only test image).

From sources:
- Mi-Thorium unified Mi8937 family, the same kernel (msm-4.19) and TWRP tree as santoni. RobustBoot's kernel
  `Image.gz-dtb` already carries ugg's device tree (7th of 7 appended; checked 2026-12-16), so the santoni-built
  base image should start on ugg: LK picks the tree by msm-id/board-id (ugg: board-id <8 0>).
- Device tree (Mi-Thorium kernel_devicetree_xiaomi-msm8937, ugg.dts): model "Qualcomm Technologies, Inc.
  MSM8940-PMI8937 MTP", compatible `xiaomi,ugg`; PMIC PMI8937 (santoni: PMI8950).
- Touch: FocalTech FT5435 (`fts_ts-mi8937`) or Goodix GT9xx (`goodix-ts`), depending on the unit; capacitive keys
  below the screen are reported by the touch panel.
- Panels: hx-otm1901a, tm-otm1901a, shenchao-ili9881c, 720p video; brightness by DSI command (bl_ctrl_dcs).
- Partitions (Mi-Thorium mi8937 BoardConfig): super = system (3 GiB, lp metadata) + cust (512 MiB), recovery
  64 MiB, /metadata on oem; LineageOS 22 encryption as on santoni.

To confirm with a tester: the partition list and sizes, `fastboot boot` working, RAMDISK_END_MAX, the touch
name on their unit, the key devices, the framebuffer geometry, Wi-Fi, /data unlock.
