# Xiaomi Redmi Note 5A Prime / Y1 (ugg)
No phone of our own: from public sources (2026-12-16) and from testers' phones. All operations are allowed (`DEVICE_STATUS=verified`) since 2026-12-19, the
owner's decision.

## What testers report
| | |
|---|---|
| RobustBoot up to 0.7.1, Linux 7.4 | works, screen and touch included (@adiyat580, 2026-12-27) |
| RobustBoot with 4.19 | works |
| 0.7.2 | not tried yet |

## Measured on a tester's phone (2026-12-19, from another recovery)
- eMMC 29.1 GiB; GPT 48 of 48 entries used (no free entry: never add one). The names match santoni's except: no
  lksecapp/lksecappbak, and logdump (64 MiB, kept). RobustBoot's classifier on this list: 27 protected,
  7 identity, 17 other, 0 unknown.
- Sizes: boot 64 MiB, recovery 64 MiB, cust 3.1 GiB, system 4.5 GiB (lp metadata: vendor, product, odm,
  system_ext as dm devices), cache 256 MiB, persist 32 MiB, oem 256 MiB, userdata 20.2 GiB. The sources say system 3 GiB and cust 512 MiB:
  nothing in the profile depends on the sizes.
- Input: qpnp_pon, goodix-ts (this unit's touch), dt2w_pwrkey, uinput-gf (fingerprint), soc:gpio_keys, pwm-ir (IR blaster).
- Panel: `qcom,mdss_dsi_hx_otm1901a_720p_video` (one of the three below).
- The maker's device tree calls itself `qcom,msm8940-mtp`; `xiaomi,ugg` comes from RobustBoot's kernel, and the profile is picked by it.

## From sources
- Mi8937 family (Mi-Thorium's unified trees); LK picks the device tree by msm-id/board-id (ugg: board-id <8 0>). PMIC PMI8937 (santoni: PMI8950).
- **Touch: one of two chips**, FocalTech FT5435 (`fts_ts-mi8937`) or Goodix GT9xx (`goodix-ts`), which share one reset pin. With Linux 7.4 both drivers
  waited for each other; since 0.6.2 the kernel asks which chip answers. The keys below the screen are part of the touch panel.
- Panels: hx-otm1901a, tm-otm1901a, shenchao-ili9881c, 720p video; brightness by DSI command (bl_ctrl_dcs).
- /metadata on oem; LineageOS 22 encryption as on santoni.

## Not measured
RAMDISK_END_MAX (santoni's value is used), the /data unlock, USB drives (OTG).
