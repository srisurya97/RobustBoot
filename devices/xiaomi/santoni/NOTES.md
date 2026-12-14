# Xiaomi Redmi 4X (santoni)
Measured on 2026-12-13 (LineageOS 22.2, kernel 4.19.325; TWRP 3.7.1 in recovery).

- SoC msm8940 (Mi8937 family, Mi-Thorium unified trees). eMMC `/dev/block/mmcblk0`, 512-byte sectors, GPT.
- Bootloader: LK (aboot), unlocked, "critical unlocked: true". `fastboot boot` (RAM) works.
- LK appends `androidboot.mode=charger` after the boot image's cmdline: charger detection can't trust androidboot.mode.
- Boot image header v0, page 2048, `Image.gz-dtb` (7 DTBs appended). No vbmeta, no dtbo, no A/B.
- Retrofit dynamic partitions: super = system (lp metadata) + cust; group `mi8937_dynpart`, about 99% full.
- /data: f2fs, FBE v2 + metadata encryption; keys under /metadata = the `oem` partition (linked set oem+userdata).
- Kernel: `MODULE_SIG_FORCE=y`, `DEVTMPFS` off, pstore/ramoops works. ROM kernel has `PRONTO_WLAN=y`.
- Wi-Fi bring-up: WCNSS firmware from the modem partition, config from persist, `wcnss_service`, then
  `echo sta > /sys/module/wlan/parameters/fwpath`, then wpa_supplicant + DHCP. `persist/wlan_mac.bin` is absent.
- USB data link is flaky (ulpi_write timeouts): every transfer must be resumable and verified.
- TWRP: official TeamWin twrp-12.1 + Mi-Thorium trees; our `twrp/product` recreates the unpublished
  `mi8937_4_19` product, and must export the real `device/xiaomi/mithorium-common` Soong namespace.
- Display (measured 2026-12-14 in TWRP): fb0 720x1280, virtual 720x2560 (double buffer), 32 bpp RGBX, stride 2944
  bytes (736 px: 16 px padding per line). MDSS needs a display update (FBIOPUT_VSCREENINFO) to show new pixels.
- Touch: `fts_ts-mi8937` (event4), multitouch protocol B only (no ABS_X/ABS_Y), range 0..720 x 0..1280 = pixels.
  Keys: `qpnp_pon` (power, event0), `soc:gpio_keys` (volume, event5).

## Accelerometer (auto-rotate)

The ICM20607 accelerometer is wired to the ADSP (Qualcomm sensor hub, `CONFIG_SENSORS_SSC`), not to the kernel: no IIO
accelerometer, no input device, and nothing answers on the application processor's I2C buses (checked 2026-12-14).
The ADSP is only started by Android (in recovery `/sys/bus/msm_subsys` shows it OFFLINING), and the readings come
through Qualcomm's sensor daemon over QMI. So in RobustBoot, auto-rotate finds no sensor here and the orientation
chosen in Settings is used.
