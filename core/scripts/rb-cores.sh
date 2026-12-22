#!/system/bin/sh
# rb-cores.sh: CPU cores online. RobustUI draws 60 frames a second on one (tools/device/bench-ui.sh), so the others are
# off while nothing works: less heat and battery. rb-do.sh turns them all on for as long as it runs.
#   rb-cores.sh low | all
C=/sys/devices/system/cpu
# started from boot: the menu starts a system from here (kexec), always with every core
[ "$1" = low ] && grep -q "rb.slot=boot" /proc/cmdline && exit 0
for c in $C/cpu[1-9]*; do
    [ -e $c/online ] || continue
    case $1 in low) v=0 ;; all) v=1 ;; *) echo "usage: rb-cores.sh low|all" >&2; exit 2 ;; esac
    [ "$(cat $c/online)" = $v ] || echo $v > $c/online 2>/dev/null
done
if [ "$1" = all ]; then for g in $C/cpu*/cpufreq/scaling_governor; do echo ondemand > $g 2>/dev/null; done; fi
exit 0
