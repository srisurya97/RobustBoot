# RobustBoot in the recovery partition

`tools/host/make-recovery.sh <vendor/codename> <base recovery.img> <rb-ui> <model.txt> <out.img>` adds RobustBoot to a
TWRP-based recovery image (header v0). It only adds files to the ramdisk (`bootimg.py ramdisk-add`; every original
entry stays byte-identical, owners root, compression kept):

| File in the ramdisk | What it is |
|---|---|
| `/system/bin/rb-ui` | the UI (static musl) |
| `/system/bin/rb-ui-start.sh` | from `core/recovery/rb-ui-start.sh.in`, filled from device.env (framebuffer, pixel format, touchscreen name, SD mount) |
| `/system/etc/init/robustboot.rc` | `core/recovery/robustboot.rc`; TWRP's init loads every .rc there |
| `/rb/model.txt` | what rb-ui shows until rbd builds it live |
| `/system/bin/rb-kexec-boot.sh` | `core/recovery/rb-kexec-boot.sh`: starts a system from its boot image with kexec (Boot > Start it now, the boot menu) |
| `/system/bin/kexec`, `/rb/bin/busybox` | from the rb-tools bundle |
| `/rb/own-cmdline.txt` | the base image's own command line, so the kexec script can tell what the bootloader added |

## How it starts

1. TWRP starts as usual and does its startup work (mounts, decryption services, adbd).
2. When TWRP's `recovery` service runs and `rb.ui.mode=robustboot` (set on init), init starts `rb-ui`.
3. rb-ui-start.sh waits for the SD card mount (at most 10 s) plus 2 s, stops TWRP's UI and runs rb-ui; the touchscreen
   is found by name (`--touch-name`), since event numbers can change.
4. If rb-ui exits (Reboot > TWRP, exit code 3, or a crash), the script sets `rb.ui.mode=twrp` and starts TWRP's UI
   again; it stays until the next boot. Log: /tmp/rb-ui.log.

Reboot targets System, RobustBoot, Bootloader and Power off are wired (init's `sys.powerctl`, like TWRP's buttons).
fastbootd and EDL are not.

## santoni, 2026-12-14

- Base: our TWRP 3.7.1 build with the RobustBoot kernel (4.19.325-Mi8937v2-RobustBoot); model
  `model-phone-fresh.txt` (started from recovery, boot holds LineageOS 22.2).
- Image sha256 `423cb060286097a77be8b9bde728b5050d5922fffaee13ce98d8da88cabb8df2`, 34,328,576 bytes (partition 64 MiB);
  kept in `build/robustboot-recovery/`.
- Tested with `fastboot boot` first: rb-ui started by itself; Reboot > TWRP brought TWRP's UI back.
- Before flashing, the recovery partition matched the backup exactly (sha256 `20dc5b94...`, the whole 64 MiB).
- Flashed with `fastboot flash recovery`; LineageOS started normally; `adb reboot recovery` started RobustBoot; the
  read-back of the first 34,328,576 bytes matched; Reboot > System started LineageOS.

Later flashes the same day: `robustboot-recovery-2026-12-14b.img` (kexec start), then
`robustboot-recovery-2026-12-14c.img` (sha256 `b92d0d7f...`: pinned title bar), then
`robustboot-recovery-2026-12-14d.img` (sha256 `28f38e8c...`: what the zip writes, auto-rotate), then `-14e` (Boot in RAM, since removed) and
`robustboot-recovery-2026-12-14f.img` (sha256 `f3656747...`), each tested with `fastboot boot` first and
read back after flashing. See docs/TESTS.md.

## Putting TWRP back

    fastboot flash recovery ../backup/2026-12-13-live/recovery.img

(the exact image that was there before, from the verified backup).
