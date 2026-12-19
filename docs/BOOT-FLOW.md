# What the phone shows, from power-up

Sources: `core/init/` (inittab, rb-init.sh), `core/scripts/rb-ui-start.sh`, `rb_ui_power_up()` in
`core/rb-ui/src/screens/28-registry.c`. Steps 2 and 3 are RobustBoot's own base (0.3.0, no TWRP); the RAM test on
santoni is still to do.

## 1. Bootloader (the phone's own, same in every case)
The vendor logo (splash partition; RobustBoot never changes it). The bootloader then starts:
- **boot**: a normal power-up;
- **recovery**: Volume Up held, or the restart reason "recovery" (Reboot > Recovery, `adb reboot recovery`), or a
  "boot-recovery" command in misc.
On santoni LK appends `androidboot.mode=charger` when powered on by a charger (`QUIRK_LK_APPENDS_CHARGER_MODE`).

## 2. Kernel and RobustBoot's init (no picture of its own)
busybox init runs `rb-init.sh`: /proc, /sys, devtmpfs, the phone's profile (picked by device tree from /rb/devices/), partition links, properties (`rb-props`), the super map
(`rb-lp`), CPU cores. Then it starts adb (`rb-adbd.sh`, respawned) and `rb-ui-start.sh` once. Nothing is drawn
yet: the bootloader's logo should stay on the panel for this short gap (to confirm on the phone).

## 3. The splash
`rb-ui --splash`: the name, a progress bar, the newest lines of `/tmp/rb-start.log`. Meanwhile:
1. misc: a "boot-recovery" left by another recovery or an installer is cleared (else every restart would land here);
2. /cache (boot items and settings) and the SD card are mounted;
3. **started from boot at power-up only**: if recovery holds a launched system's image, RobustBoot is put back into
   recovery (read back and compared). If that image never reached its own /init, the last launch failed: noted,
   and the menu will show with no countdown;
4. the phone model (`rb-model.sh`).

## 4. The first screen
| Started from | Shows |
|---|---|
| boot, power-up | the **boot menu** when it is set to always show, when there is more than one system, or the last launch failed; otherwise **Starting \<default>** (straight into it) |
| boot, Volume Up held | the boot menu |
| boot, Volume Down held | RobustBoot **Home** |
| recovery | **Home** (no boot menu) |

The boot menu never asks for the PIN. Home and every other screen do when the lock is on (Settings > Lock screen).
If /data is encrypted, Home shows it as locked with **Unlock now** (docs/UNLOCK.md).

## 5. Starting a system
- **Restart path** (default): the system's boot image is copied into recovery with a small first-stage script
  (`rb1/start`) and the phone restarts into it. That script puts RobustBoot back into recovery before the system's
  own /init runs; if it never ran, step 3.3 catches it at the next power-up.
- **kexec** (Settings, experimental): the kernel is started from RAM, no restart. Not used after an unlock of /data
  in the same boot (docs/UNLOCK.md): the restart path is taken instead.

If rb-ui stops, `rb-ui-start.sh` starts it again (at once the first times, then every 10 s); adb stays up meanwhile.
