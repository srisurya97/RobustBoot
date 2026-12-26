# Xiaomi Redmi Note 5A Prime / Y1 (ugg)
**From public sources, 2026-12-16; partitions, inputs and panel measured on a tester's phone 2026-12-19 (below). DEVICE_STATUS=verified since 2026-12-19, the owner's decision: all operations allowed.** (no ugg at hand; testers
from the community run `tools/device/collect-facts.sh` and a RAM-only test image).

From sources:
- Mi-Thorium unified Mi8937 family, the same kernel (msm-4.19) as santoni. RobustBoot's kernel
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

## Measured on a tester's phone (2026-12-19, from another recovery)
- Device tree under that recovery's kernel: `qcom,msm8940-mtp qcom,msm8940 qcom,mtp`, model "Qualcomm Technologies,
  Inc. MSM8940-PMI8937 MTP". No `xiaomi,ugg` there: that comes from RobustBoot's kernel, whose 7th appended tree
  has the same model and `xiaomi,ugg` (checked 2026-12-19), so the profile pick works once LK picks that tree.
- eMMC 29.1 GiB; GPT 48 of 48 entries used (no free entry: never add one). The names match santoni's except: no
  lksecapp/lksecappbak, and logdump (64 MiB, kept). RobustBoot's classifier on this list: 27 protected,
  7 identity, 17 other, 0 unknown (after logdump went to keep).
- Sizes: boot 64 MiB, recovery 64 MiB, cust 3.1 GiB, system 4.5 GiB (lp metadata: vendor, product, odm,
  system_ext as dm devices), cache 256 MiB, persist 32 MiB, oem 256 MiB, userdata 20.2 GiB. This differs from the
  sources (system 3 GiB + cust 512 MiB): the tester's layout is larger; nothing in the profile depends on the sizes.
- Input: qpnp_pon, goodix-ts (this unit's touch: Goodix), dt2w_pwrkey, uinput-gf (fingerprint), soc:gpio_keys,
  pwm-ir (IR blaster).
- Panel: `qcom,mdss_dsi_hx_otm1901a_720p_video` (one of the three in the sources).
- Still to measure, with a RAM-only RobustBoot: fastboot boot, RAMDISK_END_MAX, the display and touch under
  RobustBoot's kernel, Wi-Fi, keys.
- 2026-12-25: RobustBoot 0.5.9 with Linux 7.4, release 3, flashed on a tester's phone: works. (No log or list of functions yet.)
- 2026-12-25: the tester reports touch not working with Linux 7.4 (0.6.1). Two touch chips are possible and share one reset pin; both
  drivers then waited for each other. 0.6.2 asks which chip answers. Tried only on a santoni with a made-up second chip.

**2026-12-27:** the tester (@adiyat580) reports RobustBoot up to 0.7.1 works on ugg, screen and touch included.
