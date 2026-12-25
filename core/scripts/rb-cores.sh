#!/system/bin/sh
# rb-cores.sh: CPU cores online. RobustUI draws 60 frames a second on one (tools/device/bench-ui.sh), so the others are
# off while nothing works: less heat and battery. rb-do.sh turns them all on for as long as it runs.
#   rb-cores.sh low | all | work      work: all, at full speed (an installer unpacks on one core and waits for the storage in
#                                    between: the governor saw a half-busy core and kept it at two thirds of its speed)
C=/sys/devices/system/cpu
. /system/bin/rb-kernel.sh
[ "$1" = low ] && k_cpu_governor
# started from boot: the menu starts a system from here (kexec), always with every core
[ "$1" = low ] && grep -q "rb.slot=boot" /proc/cmdline && exit 0
[ "$1" = low ] && k_cores_sleep && exit 0   # Linux: one core left on would be awake for all that the others sleep through
for c in $C/cpu[1-9]*; do
    [ -e $c/online ] || continue
    case $1 in low) v=0 ;; all|work) v=1 ;; *) echo "usage: rb-cores.sh low|all|work" >&2; exit 2 ;; esac
    [ "$(cat $c/online)" = $v ] || echo $v > $c/online 2>/dev/null
done
case $1 in all) k_cpu_governor ;; work) k_cpu_governor performance ;; esac
exit 0
