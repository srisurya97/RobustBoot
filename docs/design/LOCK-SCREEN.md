# RobustBoot lock screen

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
