# Xiaomi Redmi Note 5A / Y1 Lite (ugglite)
No phone of our own and no tester yet. Everything here is from public sources (2026-12-30).

| Part | ugglite | ugg (Redmi Note 5A Prime) |
|---|---|---|
| Chip | MSM8917 | MSM8940 |
| PMIC | PM8937 + PMI8937 | the same |
| Screens, touch chips, charger, gauge, vibrator, sensors | the same as ugg | |
| Charging | up to 1 A | up to 2 A |
| Fingerprint | none | yes |

- The bootloader picks the device tree by msm-id `<303 0>`, board-id `<8 0>` and pmic-id `<0x10019 0 0 0>`.
- Linux 7.4: the tree is `msm8917-xiaomi-ugglite.dts`, first written by the msm89x7-mainline project; what it shares with ugg is in
  `msm8917-xiaomi-ulysse.dtsi`.
- 4.19: Mi-Thorium's tree is in the family's image.

## To ask a tester
`fastboot boot` with the 7.4 image, then: screen, touch, the three keys below the screen, adb, Wi-Fi, charging, a USB stick, and
`tools/device/collect-facts.sh`. The partition list decides whether `DEVICE_STATUS` can become verified.
