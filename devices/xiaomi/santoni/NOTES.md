# Xiaomi Redmi 4X (santoni)
Measured on 2026-12-13 with LineageOS 22.2 and kernel 4.19.325; what is different with Linux 7.4 says so.

- SoC msm8940 (Mi8937 family, Mi-Thorium unified trees). eMMC `/dev/block/mmcblk0`, 512-byte sectors, GPT.
- Bootloader: LK (aboot), unlocked, "critical unlocked: true". `fastboot boot` (RAM) works.
- LK appends `androidboot.mode=charger` after the boot image's cmdline: charger detection can't trust androidboot.mode
  (`QUIRK_LK_APPENDS_CHARGER_MODE`).
- Boot image header v0, page 2048, `Image.gz-dtb` (7 DTBs appended). No vbmeta, no dtbo, no A/B.
- Retrofit dynamic partitions: super = system (lp metadata) + cust; group `mi8937_dynpart`, about 99% full.
- /data: f2fs, FBE v2 + metadata encryption; keys under /metadata = the `oem` partition (linked set oem+userdata).
- Kernel: `MODULE_SIG_FORCE=y`, `DEVTMPFS` off, pstore/ramoops works. ROM kernel has `PRONTO_WLAN=y`.
- Wi-Fi bring-up: WCNSS firmware from the modem partition, config from persist, `wcnss_service`, then
  `echo sta > /sys/module/wlan/parameters/fwpath`, then wpa_supplicant + DHCP. `persist/wlan_mac.bin` is absent.
- USB drops off now and then under load, with every kernel; cause not known. Large transfers in pieces that are checked.
- Display (4.19, measured 2026-12-14): fb0 720x1280, virtual 720x2560 (double buffer), 32 bpp RGBX, stride 2944
  bytes (736 px: 16 px padding per line). MDSS needs a display update (FBIOPUT_VSCREENINFO) to show new pixels.
- Touch: `fts_ts-mi8937` (event4), multitouch protocol B only (no ABS_X/ABS_Y), range 0..720 x 0..1280 = pixels.
  Keys: `qpnp_pon` (power, event0), `soc:gpio_keys` (volume, event5).
- Accelerometer (ICM20607): behind the ADSP (Qualcomm's sensor processor), not on the kernel's I2C buses. RobustBoot does not start the ADSP, so it does
  not turn the picture by itself. The kernel for whole systems does start it.
