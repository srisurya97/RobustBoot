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

Storage (rbd, not done): a salted, slow hash (scrypt) of the PIN in RobustBoot's own settings on /cache, with the
SD-card copy as backup. The demo model uses `lock_pin_demo`.
