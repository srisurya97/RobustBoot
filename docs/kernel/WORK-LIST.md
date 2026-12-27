# Linux 7.4: work list

Every open and closed point of the display, graphics, battery and whole-phone work. `[ ]` open, `[~]` in work, `[x]` done
and checked on the phone (with how), `[!]` cannot be done here (with why). New findings are added when found.

**Not faults: the limits of the test system** (its small init). The hardware watchdog restarts the phone if that init does not
run within the time on its command line (`watchdog.open_timeout=`) or stops; it restarts by itself when nobody reaches it in
time; a panic restarts after 10 s. Before a restart is called a fault, the kept kernel log must show another cause than these.

**Decided 2026-12-25:** RobustBoot's own kernel has what it needs and stays on the bootloader's framebuffer. The full support
goes into a kernel of its own, tested with `fastboot boot`; RobustBoot holds nothing made for these tests. 4.19 is no longer developed, but releases are still made with it.

Rules: kernel changes and santoni's configuration go to the fork's `robustboot-mainline-7.4`; here is only the configuration of
RobustBoot's own kernel (`families/xiaomi/mi8937/kernel-mainline/`). What mainline lacks is ported from the phone's earlier kernels.

## A. Safety
- [x] A hanging kernel ends by itself (an endless loop started by kexec: the watchdog, RobustBoot from boot back after 42 s)
- [x] A hanging kernel, also in suspend: the power chip's watchdog restarts the phone after 60 s (tried)
- [x] A restart from a kernel whose power controller (RPM) no longer answers hung before any kernel ran. Now nothing is restarted there: the power chip's watchdog ends it (tried in that state: back after 73 s)

## B. Found on the way (RobustBoot's kernel, parked)
- [x] The display through Linux's own driver starts at the first try: DPU, DSI, the ebbgDJN panel, backlight; 60 frames/s, no underrun
- [~] A kernel with it hands a dark display to the next one (4.19 then has none). A hand-over was written, not yet working; RobustBoot
  does not need it (it hands over the bootloader's), a system that starts others by kexec would
- [ ] "a53mux: RCG did not update its configuration" in the kept log when a kexec leaves 7.4

## C. The whole phone (the kernel fork; to try it: its `tools/testing/santoni`)
- [x] C1 starts from the bootloader (`fastboot boot`, 15 s to adb) and from RobustBoot's boot menu, log on the screen, small init, adb over USB
- [x] C2a display: DPU, DSI, the ebbgDJN panel by the bootloader's name for it; 60 frames/s, 0 underruns, no warnings
- [x] C2b off and on 25 of 25, 0 underruns, brightness follows; the panel is asked at its start and every 5 s, and started again when it does not run (2026-12-27)
- [ ] C2c the other two panels (hx8394f BOE, ili9881c EBBG): untested, no such phone here
- [~] C2d the maker's own values for all 19 panels of Xiaomi's phones (santoni, ugg, land, prada, riva, rolex): supply order and pauses, link timing, spread spectrum, status; for the chips in general the PHY and PLL set up as the maker does. Tried on santoni with ebbgDJN; the others are only built
- [x] C3 touch (five fingers, whole screen) and the three keys, tried by hand
- [x] C4 GPU (Adreno 505, OpenGL ES 3.1): eight pictures equal to the software renderer's; 475 MHz with its own voltage step; glmark2 214; off when idle. (glmark2's own validation fails on the display: it reads a buffer already swapped)
- [ ] C5 eMMC and SD card: speed against 4.19
- [x] C6 Wi-Fi: joins in 2 s, 0 of 30 pings lost, 8/7 Mbit/s at -68 dBm (this phone's antenna is faulty). The radio had refused to start on 2 of 4 boots: its supplies and clock were dropped after its firmware was up; kept on now, 6 of 6; and it asks for its bus. Bluetooth: it had failed on 6 of 8 fresh starts (two resets directly after each other); with a pause 12 of 12. Its firmware stopped and started again without a restart of the phone: 6 of 6 (the "ready" of the first start counted for the second: fixed)
- [~] C7 modem: starts, all its services answer (LTE, voice, SIM, data, location), IMEI there, storage served read-only from copies. No SIM card in the phone; without one it finds the two LTE networks here, registering not tried. Stopped and started again: 90 of 90 (it was reset before it had finished, its shutdown-ack was missing in the device tree; quick restarts had frozen the phone)
- [x] C8 GPS: position found under the open sky, 16 m, 20 satellites heard of 38 listed (up to 34 dB); at a window none. The session must stay with one program, the modem be online and the engine unlocked
- [x] C9 sensors: accelerometer (9.1 m/s2), gyroscope, compass; proximity 0 free, 1 covered; light (new driver) 36 lux in the room, 0 covered, 464 under a lamp
- [x] C10 audio: loudspeaker (new driver for its AW87319 amplifier), earpiece, both microphones, heard with each other; headset not tried (none plugged in)
- [x] C11 cameras: rear (S5K3L8, 4208x3120, 30 frames/s) and front (OV5675, 2592x1944, 27 frames/s): colour bars and light right; torch. Through either VFE, and both cameras at once in full size (15 of 15 starts): the driver had no buffer size for the second
- [x] C12 video codec: H.264 and HEVC decoded (H.264 bit by bit as in software, 113 frames/s at 720p), H.264 encoded at 480p to 1080p, 20 of 20 (it stalled after some hundred pictures before)
- [~] C13 charging, battery gauge: there; the current is right (microampere, about 0 when full, 0.26 A seen while charging); reading it takes 0.6 s. Charging from about half: tested by the user, 2026-12-27; from nearly empty not yet
- [x] C14 USB: device; host with an OTG adapter: a stick found twice of two, 5.06 V supplied, back to device mode
- [x] C15 vibration: 20 of 20 with the driver, full and half strength. It had been silent for a day with the same software: the motor's contact, to be pressed when the back is opened. LEDs [x]; infrared (santoni's Android tree has none); fingerprint (needs a closed library)
- [x] C16a CPU: 99 % asleep at rest, clusters in their deepest state; suspend: 24 of 24, woken by the clock; the whole processor side off in it
- [x] C16b memory and system buses by need, power controller's clocks let go: suspend reaches the chip's deepest state (`vmin`, 43 of 45 s, Wi-Fi joined). The power controller falling silent: its answers were lost late in suspend (interrupt off), all later ones were then one off. Fixed; 33,000 speed changes without a timeout
- [x] C17 unused clocks and power domains off (`*_ignore_unused` gone); the audio DSP sleeps when nothing plays
- [x] C19 voltage of the main supply (VDD_CX): nothing asked for it but the display; now GPU, codec and cameras do
- [x] C20 SD card: writes 4.1 MB/s, reads 21: what this card is made for (8 GB, 2012, speed class 4)
- [x] C18 the start: 2.5 to 4.9 s to init. It had taken 2.6 to 21.8 s by chance: the bootloader leaves four cores at 19.2 MHz, and what ran there before the clock driver came crawled
- [x] C21 eMMC: the processor that takes its interrupt slept between the requests; kept ready while it is in use: 128 KiB pieces 108 -> 163 MB/s, 1 MiB 153 -> 177. (206 with every processor awake at full speed: not worth the battery)
- [ ] C22 the chip's deepest sleep is not reached after the modem was stopped: the power controller still counts it as awake. Tried, no help: releasing its reset afterwards, as Android does
- [x] C23 USB host speed: the controller's streaming mode was off; on: a stick reads at 15.4 instead of 10.4 MB/s, 21 with requests of 1 MiB (a system can set them: `max_sectors` of the disk)
- [x] C24 the boot log's warnings and errors: 32 before, 5 to 7 now; left: the bootloader's (no random seed, kernel position), firmware files the test system does not have, one harmless device link (labibb)
- [x] C26 the kernel's options against Android's and the kernel's documentation: energy aware scheduling with this phone's core costs (light work on the slow cores 51 -> 98 %), lazy RCU (at rest 230 -> 147 interrupts a second, cores in deep sleep 94.3 -> 99.6 %), fq_codel, large pages on request, fscrypt and dm default-key
- [x] C25 RobustBoot's own kernel (0.6): from the same source as the whole phone's; the bootloader's picture names what it needs, so nothing unused stays on; buses by need, deep sleep, every core left to the scheduler, the screens at full speed (a picture 7 ms instead of 10); the graphics unit's driver

## D. At the end
- [x] D1 the final kernel to a small init, log on santoni's screen (captured 2026-12-25)
- [x] D2 fork and repository: commits, configs, merges into the main branches (2026-12-25)
- [x] D3 cleanup (2026-12-25); kept: the original backup of all partitions, the rescue files, 0.5.8 and the published 0.5.9 r3
