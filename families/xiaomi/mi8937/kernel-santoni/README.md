# The whole phone on Linux 7.4

A kernel with every part of santoni, apart from RobustBoot's own (`../kernel-mainline`), and a small system to start it with
from RobustBoot's boot menu like any other. Same source and branch: `../kernel-mainline/source.env`.

- `santoni_defconfig`, `pmos.config`, `santoni.config`: the configuration, copies of the source's `arch/arm64/configs/`
  (`build.sh` refuses when they differ)
- `build.sh`: kernel, modules, device tree; `image.sh`: the boot image; `rootfs/`: what the small system adds to busybox and adbd
- into the boot menu, as any system whose boot image is in `boot`: flash the image to `boot` in RobustBoot, then *Install RobustBoot
  to boot*, which keeps what `boot` held as an entry
- `start.sh`: a trial from the computer through a running RobustBoot, without an entry; quicker: `fastboot boot <image>`

The small system prints the kernel's log on the screen, loads the drivers and offers adb over USB. It has no user space for the
modem, sound or graphics. It writes to no partition. Firmware is read from the phone's own `modem` partition; none is in the image.
What works is in `docs/MAINLINE-TODO.md`.

**A trial always comes back**: unless somebody reaches it over adb and makes `/run/stay` (good for 30 minutes, then touch it again),
it restarts after `santoni.minutes` (5). A kernel that hangs is ended by the processor's watchdog, and one whose restart hangs by the
power chip's, both fed by the system's init. Started from the boot menu it runs until it is switched off.
