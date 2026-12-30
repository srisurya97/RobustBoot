# msm89x7: the family's phones without a profile

- Sources: Mi-Thorium's device trees in the family's 4.19 kernel (2026-12-27). The image has those of land, prada, riva, rolex,
  ugglite, santoni and ugg; tiare and riva-oreo share a board id with others and are not built in.
- Only the 4.19 image can start on them: the Linux 7.4 one has the device trees of santoni, ugg and ugglite, which have profiles of their own.
- Tried on such a phone: nothing yet. Asked of a tester: `fastboot boot`, then screen, touch, keys, adb, Wi-Fi, and
  `tools/device/collect-facts.sh`.
