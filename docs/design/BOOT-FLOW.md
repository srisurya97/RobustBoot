# What the phone shows, from power-up

Sources: `core/init/` (inittab, rb-init.sh), `core/scripts/rb-ui-start.sh`, `rb_ui_power_up()` in
`core/rb-ui/src/screens/28-registry.c`.

## 1. Bootloader (the phone's own, same in every case)
The vendor logo (splash partition; RobustBoot never changes it). The bootloader then starts:
- **boot**: a normal power-up;
- **recovery**: Volume Up held, or the restart reason "recovery" (Reboot > Recovery, `adb reboot recovery`), or a
  "boot-recovery" command in misc.
On santoni LK appends `androidboot.mode=charger` when powered on by a charger (`QUIRK_LK_APPENDS_CHARGER_MODE`).

## 2. Kernel and RobustBoot's init (no picture of its own)
busybox init runs `rb-init.sh`: /proc, /sys, devtmpfs, the phone's profile (picked by device tree from /rb/devices/), partition links, properties (`rb-props`), the super map
(`rb-lp`), CPU cores. Then it starts adb (`rb-adbd.sh`, respawned) and `rb-ui-start.sh` once. Nothing is drawn
yet.

## 3. The splash
`rb-ui --splash`: the name, a progress bar, the newest lines of `/tmp/rb-start.log`. Meanwhile:
1. misc: a "boot-recovery" left by another recovery or an installer is cleared (else every restart would land here);
2. /cache (boot items and settings) and the SD card are mounted;
3. **a system chosen before this restart** (`start-next`) starts now; recovery is not touched, whatever it holds
   (docs/design/BOOT-MENU.md). A system started less than two minutes ago did not get going: the menu shows, no countdown;
4. the phone model (`rb-model.sh`).

## 4. The first screen
| Started from | Shows |
|---|---|
| boot, power-up | the **boot menu** (always, as set at first; or only with more than one system); also when the last start failed or no default is set. Otherwise **Starting \<default>** |
| boot, Volume Up held | the boot menu |
| boot, Volume Down held | RobustBoot **Home** |
| recovery | **Home** (no boot menu) |

The boot menu never asks for the PIN. Home and every other screen do when the lock is on (below).
In recovery an encrypted /data is opened in the background; files behind a screen lock wait for its PIN in Storage
(docs/design/UNLOCK.md). Started from boot it stays closed until asked for: a system can then start without a restart first.

## 5. Starting a system
By kexec, without writing a partition: [BOOT-MENU.md](BOOT-MENU.md), "Starting a system".

If rb-ui stops, `rb-ui-start.sh` starts it again (at once the first times, then every 10 s); adb stays up meanwhile.

## The lock screen
Settings > Lock screen:
- **Lock RobustBoot** on/off. Turning it on without a PIN asks for one first (4 to 8 digits).
- **Lock after** 15 s, 1 min, 5 min or 15 min without a touch.
- **Change PIN**.

With the lock on, RobustBoot starts locked and locks again after the chosen time. While locked only the lock screen
and the boot menu are built: the menu starts systems without the PIN (each system has its own lock), but its
"RobustBoot" button asks for it. Five wrong PINs: wait 30 s.

What it protects: someone holding the phone cannot use RobustBoot's tools (wipe, flash, backups, files). What it
cannot protect: with the bootloader unlocked, a computer can `fastboot boot` other software. The phone's data keeps
its own encryption either way.

The PIN itself is not stored: a salt and a hash of it are in `/cache/robustboot/settings.conf`. The hash is a simple one, made
slow by repeating (`18-lock-screen.c`): it keeps people at the phone out, not somebody who copied that file.
