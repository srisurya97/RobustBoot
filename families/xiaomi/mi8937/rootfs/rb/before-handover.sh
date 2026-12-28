# before-handover.sh: the last thing before the next system's kernel takes over (core/scripts/rb-kexec-boot.sh)
# The logo stays on the screen until the system's own display driver starts, seconds later. A system whose device tree
# does not name that picture lets go of the memory bandwidth earlier; the display chip then fills what it gets too late
# with a colour of its own, which the bootloader sets to blue: a blue band over the logo. Black, like the logo's ground.
# MDP5 of MSM8917/37/40, first DSI interface; read or written only while its power and its clocks are on.
R="/rb/bin/busybox devmem"
on() { [ $(( $($R $1) & 0x80000001 )) = 1 ]; }                  # a clock: enabled (bit 0) and not off (bit 31)
[ $(( ($($R 0x184d078) >> 31) & 1 )) = 1 ] || exit 0            # the display's power domain (bit 31: on)
on 0x184d07c && on 0x184d080 && on 0x184d088 || exit 0          # its bus, memory and core clocks
[ "$($R 0x1a6b848)" = 0x000000FF ] && $R 0x1a6b848 32 0
exit 0
