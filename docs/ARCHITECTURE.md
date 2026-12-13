# RobustBoot architecture (decided 2026-12-13)

RobustBoot uses **its own UI**, not TWRP's. TWRP/AOSP is kept only for what really needs the Android
build system, and that part is built rarely. Everything RobustBoot-specific builds locally in minutes.

## Three layers
```
┌───────────────────────────────────────────────────────────────────────────────┐
│ 3. RobustBoot (ours, fast local build: minutes)                               │
│    rb-ui   touch UI (LVGL, fbdev + evdev), a client only                      │
│    rbd     the daemon: every action (backup, restore, flash, Wi-Fi, adb keys) │
│            write guard enforced HERE, so UI, adb and scripts obey it equally  │
│    robustboot  CLI for adb/ssh, same protocol as rb-ui                         │
│    rb-tools    static upstream tools; init.robustboot.rc; device profile      │
├───────────────────────────────────────────────────────────────────────────────┤
│ 2. Platform (from the AOSP/TWRP tree, rebuilt rarely, cached as an artifact)  │
│    init, ueventd, linker + bionic, adbd/minadbd, logd, toybox, sepolicy,      │
│    keymaster/gatekeeper/keystore2/qseecomd stack, later rb-decrypt            │
├───────────────────────────────────────────────────────────────────────────────┤
│ 1. Kernel (ours, tools/kernel/run.sh: about 15 min from scratch, minutes after)│
└───────────────────────────────────────────────────────────────────────────────┘
       assembled by tools/image/ (mkbootimg): seconds, no Android build
```

## Why not TWRP's UI
- TWRP's GUI (XML themes, its own widget engine) is hard to extend and is fused with its backend in one
  `recovery` binary. RobustBoot's features (write guard, RBF, boot-image store, Wi-Fi adb) need a backend that
  the UI, adb and scripts all share; a UI must not be able to bypass the guard.
- A new UI in TWRP still means a 1 h 40 min AOSP build per change (27,832 build steps in CI run 2, mostly
  Android itself). Our own UI is a static program built in the rb-tools container: minutes, and it can be previewed
  on the Mac (LVGL's SDL simulator) without the phone.

## UI choice: LVGL
| Option | Verdict |
|---|---|
| **LVGL** (C, MIT) | **chosen**: made for embedded touch screens, has fbdev/DRM and evdev drivers, static musl build, ~1 MB, SDL preview on the Mac |
| TWRP GUI | rejected (above) |
| AOSP minui text menu | too limited (volume keys only) |
| Qt / Flutter | too big for a recovery ramdisk, slow to build |
| Web UI only | needs a second device; kept as a later *extra* client of rbd, not the main UI |

Display and input are device facts (`DISPLAY_*`, `INPUT_*` in device.env). Resolution is read from the framebuffer
at runtime, not configured.

## Decryption (/data)
TWRP's FBE/metadata decryption lives inside its `recovery` binary. RobustBoot's core jobs don't need it: RBF
backups are raw partitions and the userdata backup is optional. So:
1. First releases: no file-level /data access (raw backup/restore still covers userdata).
2. Later: `rb-decrypt`, TWRP's crypto code (bootable/recovery/crypto) as a stand-alone binary in the platform layer.

## Build-time decisions
| What | Decision |
|---|---|
| Per-change builds | never AOSP: assemble platform artifact + kernel + layer 3 locally |
| Platform build (CI) | only when platform inputs change; ccache kept between runs (actions/cache) |
| Removed from the image | TWRP GUI and resources (`/twres`, `/res/images`, `recovery`'s UI role), TWRP app, nano, bash, duplicate tools replaced by rb-tools |
| Removed locally | old `rb-kernel-src` volume (6.4 GB duplicate of the per-device volume) |
