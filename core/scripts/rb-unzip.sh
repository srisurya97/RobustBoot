#!/rb/bin/busybox sh
# unzip: busybox's, and for a zip with a file of 2 GiB or more (ZIP64: busybox takes its size for 4294967295) libarchive's,
# for the ways RobustBoot and installers use it: -l zip; -p zip file...; [-oqjn] zip [file...] [-d folder]
BB=/rb/bin/busybox; T=/rb/bin/bsdtar
plain() { exec $BB unzip "$@"; }
z=""; for a in "$@"; do case $a in -*) ;; *) [ -f "$a" ] && z=$a; break ;; esac; done
[ -n "$z" ] && [ "$($BB stat -c %s "$z")" -gt 1000000 ] || plain "$@"
$BB unzip -l "$z" 2>/dev/null | $BB awk '$1 >= 2147483647 && NF > 3 {b = 1} END {exit !b}' || plain "$@"

mode=x; dir=.; flat=""; keep=""; n=0; seen=""
for a in "$@"; do case $a in -*[!-lpoqjndx]*) plain "$@" ;; -x) plain "$@" ;; esac; done
while [ $# -gt 0 ]; do
    a=$1; shift
    case $a in
    -d) dir=$1; shift ;;
    -*) case $a in *l*) mode=l ;; esac; case $a in *p*) mode=p ;; esac
        case $a in *j*) flat=1 ;; esac; case $a in *n*) keep=1 ;; esac ;;
    *) if [ -z "$seen" ]; then seen=1; else n=$((n + 1)); eval "f$n=\$a"; fi ;;
    esac
done
set --; i=1; while [ $i -le $n ]; do eval "set -- \"\$@\" \"\$f$i\""; i=$((i + 1)); done
case $mode in
l)  $T -tvf "$z" -- "$@" | $BB awk 'BEGIN {print "  Length      Date    Time    Name\n---------  ---------- -----   ----"}
        {l = $0; for (i = 1; i < 9; i++) sub(/^ *[^ ]+ +/, "", l); printf "%9s  01-01-1980 00:00   %s\n", $5, l; s += $5; n++}
        END {printf " --------                     -------\n%9.0f                     %d files\n", s, n}' ;;
p)  exec $T -xOf "$z" -- "$@" ;;
x)  $BB mkdir -p "$dir"
    [ -z "$flat" ] || set -- -s '|.*/||' "$@"
    exec $T -x ${keep:+-k} -f "$z" -C "$dir" --no-same-owner "$@" ;;
esac
