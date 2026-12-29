#!/system/bin/sh
# rb-part-class.sh [name...]: the write class of partitions of the phone's own disk, "name class source" a line
# (no names: every partition on it). Classes, first match wins:
#   protected  in the device's partitions.conf or the built-in rules (/rb/qcom-partitions.conf)
#   identity   the same
#   other      writable: the same files' writable and keep lists, or made by RobustBoot (/cache/robustboot/made)
#   unknown    on the phone's own disk and in none of them: RobustBoot writes nothing to it (TWRP's way: what its
#              fstab does not list, it does not offer)
# A name not on the disk (one about to be made) is protected or identity by the rules, else other.
# Partitions of other disks (SD card, USB) have no by-name link: they are the user's and are not classed here.
# rb-part-class.sh --missing: the profile's names this phone does not have (a profile written for another layout).
# rb-part-class.sh --apply [name...]: the write guard in the kernel: protected, identity and unknown partitions are
#   made read-only (blockdev --setro: the kernel refuses every write, from any program: zip installers, the
#   terminal, adb shell dd), the others writable. Run at start (rb-init.sh, rb-ui-start.sh), for every new partition
#   (rb-hotplug.sh) and after every rb-do operation (a table change makes new devices, writable). Two things lift
#   it, for the one partition they write: rb-do's restore of the phone's own backup, and rb-labels.sh (persist).
B=/rb/bin/busybox
BYNAME=$(sed -n 's/^BYNAME=//p' /rb/device.env 2>/dev/null); BYNAME=${BYNAME:-/dev/block/by-name}
G=/rb/qcom-partitions.conf; P=/rb/partitions.conf; M=/cache/robustboot/made
if [ "$1" = --apply ]; then
    shift; ro=0; rw=0
    for l in $(sh $0 "$@" | $B awk '{ print $1 ":" $2 }'); do
        d=$BYNAME/${l%%:*}; [ -e "$d" ] || continue
        case ${l#*:} in
        other) $B blockdev --setrw "$d" 2>/dev/null; rw=$((rw + 1)) ;;
        *)     $B blockdev --setro "$d" 2>/dev/null; ro=$((ro + 1)) ;;
        esac
    done
    echo "write guard: $ro read-only, $rw writable"
    exit 0
fi
mode=class; [ "$1" = --missing ] && { mode=missing; shift; }
T=/tmp/rb-pc.$$
{ $B ls $BYNAME 2>/dev/null | sed 's/^/disk /'; for n in "$@"; do echo "ask $n"; done; } > $T
$B awk -v mode=$mode '
function base(n) { sub(/(_?bak|_a|_b)$/, "", n); return n }
function in_(a, n) { return (n in a) || (base(n) in a) }
FILENAME !~ /rb-pc\./ && /^[[:space:]]*#/ { next }
FILENAME !~ /rb-pc\./ && FILENAME !~ /made$/ {
    src = FILENAME ~ /qcom-partitions/ ? "built-in" : "profile"
    for (i = 2; i <= NF; i++) {
        if ($1 == "protected") prot[$i] = src
        else if ($1 == "identity") iden[$i] = src
        else if ($1 == "writable" || $1 == "keep") wr[$i] = src
        if (src == "profile" && $1 ~ /^(protected|identity|writable|keep)$/) named[$i] = 1
    }
    next
}
FILENAME ~ /made$/ { if ($1 != "") made[$1] = 1; next }
$1 == "disk" { ondisk[$2] = 1; if (!asked) order[++nd] = $2; next }
$1 == "ask"  { asked = 1; q[++nq] = $2; next }
function cls(n,  b) {
    b = base(n)
    if (n in prot) return "protected " prot[n]; if (b in prot) return "protected " prot[b]
    if (n in iden) return "identity " iden[n];  if (b in iden) return "identity " iden[b]
    if (n in wr) return "other " wr[n];         if (b in wr) return "other " wr[b]
    if (n in made) return "other made"
    return (n in ondisk) ? "unknown none" : "other new"
}
END {
    if (mode == "missing") { for (n in named) if (!(n in ondisk)) print n; exit }
    if (nq) for (i = 1; i <= nq; i++) print q[i], cls(q[i])
    else for (i = 1; i <= nd; i++) print order[i], cls(order[i])
}' $G $P $( [ -r $M ] && echo $M ) $T
r=$?; rm -f $T; exit $r
