#!/system/bin/sh
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# rb-addon.sh: what a plugin is, and starting one (the standard: docs/design/ADDONS.md). It knows none by name.
#   rb-addon.sh look <zip or folder>    what its addon.prop says, a line each, and: signature=signed|other|none|bad, signer=,
#                                       size= (bytes of addon.img), no= (why it cannot be used here). 1: it is not a plugin
#   rb-addon.sh start <folder> <frame file> <folder file> [arguments]    checks it again, then runs it locked in (rb-addon)
# addon.prop is the only text that is signed; it holds the SHA-256 of addon.img, so the signature covers all of it.
B=/rb/bin; BB=$B/busybox; KEYS=/rb/keys/addons.gpg
KNOWN_RIGHTS=" screen network downloads background report "
T=/tmp/.rb-addon.$$; umask 077
val() { sed -n "s/^$1=//p" "$T/addon.prop" | head -1 | tr -d '\000-\037\177'; }
at_least() {   # version wanted: is it as new as that
    awk -v a="$1" -v b="$2" 'BEGIN { split(a, x, /[^0-9]+/); split(b, y, /[^0-9]+/); for (i = 1; i < 5; i++) if (x[i] + 0 != y[i] + 0) exit (x[i] + 0 < y[i] + 0); exit 0 }'
}
unknown() { echo "it needs a newer RobustBoot ($1)"; }
why_not() {   # the first thing that stops it, in words for the screen; nothing: it can be used
    [ -e /proc/self/ns/user ] && [ -e /proc/self/ns/pid ] || { echo "plugins need RobustBoot with Linux 7.4: this kernel cannot keep them in a sandbox"; return; }
    [ "$(val addon)" = 1 ] || { unknown "plugin standard $(val addon | cut -c1-8)"; return; }
    case $(val id) in ""|?|[!a-z]*|*[!a-z0-9-]*|?????????????????????????????????*) echo "its id is not a valid one"; return ;; esac
    [ -n "$(val name)" ] && [ -n "$(val version)" ] || { echo "it has no name or version"; return; }
    case $(val versionCode) in ""|*[!0-9]*|??????????*) echo "its versionCode is not a number"; return ;; esac
    [ "$(val type)" = app ] || { unknown "type $(val type | cut -c1-16)"; return; }
    [ "$(val arch)" = arm64 ] || { echo "it is made for $(val arch | cut -c1-16), not for arm64"; return; }
    rb=$(sed -n 's/^ro.robustboot.version=//p' /rb/prop.default); min=$(val minRobustBoot)
    [ -z "$min" ] || at_least "$rb" "$min" || { echo "it needs RobustBoot $(echo "$min" | cut -c1-16) or newer; this is $rb"; return; }
    case $(val start) in ""|/*|*..*|*[!A-Za-z0-9._/-]*) echo "it does not say which program to start"; return ;; esac
    case $(val sha256) in *[!0-9a-f]*) bad=1 ;; *) [ "$(val sha256 | tr -d '\n' | wc -c)" = 64 ] && bad="" || bad=1 ;; esac
    [ -z "$bad" ] || { echo "it has no check value"; return; }
    case $(val memory) in *[!0-9]*|??????*) echo "its memory is not a number"; return ;; esac
    case ",$(val rights)," in *,screen,*) ;; *) echo "an app has to ask for the right \"screen\""; return ;; esac
    for r in $(val rights | tr -c 'a-zA-Z0-9:._-' ' '); do case $KNOWN_RIGHTS in *" $r "*) ;; *) unknown "right $r"; return ;; esac; done
    case ",$(val rights | tr -d ' ')," in *,report,*) case ",$(val rights | tr -d ' ')," in *,network,*) echo "it asks for the report of this phone and the internet: only one of them is given"; return ;; esac ;; esac
    for n in $(val needs | tr ',' ' '); do
        case $n in "kernel>="[0-9]*) at_least "$(uname -r)" "${n#*>=}" || { echo "it needs Linux ${n#*>=} or newer"; return; } ;; *) unknown "need $(echo "$n" | cut -c1-24)"; return ;; esac
    done
}
signature() {
    signer=""
    [ -s $T/addon.prop.asc ] || { sig=none; return; }
    s=$($B/gpgv -q --ignore-time-conflict --status-fd 3 --homedir $T --keyring $KEYS $T/addon.prop.asc $T/addon.prop 3>&1 >/dev/null 2>/dev/null)
    case $s in
    *" BADSIG "*) sig=bad ;;
    *" VALIDSIG "*) sig=signed; signer=$(echo "$s" | sed -n 's/^.* GOODSIG [0-9A-F]* //p' | head -1) ;;
    *" NO_PUBKEY "*|*" ERRSIG "*) sig=other ;;
    *) sig=bad ;;
    esac
}
open_it() {   # zip or folder: its addon.prop and signature into $T, the image's size in $size
    mkdir $T || exit 1
    if [ -d "$1" ]; then
        head -c 16384 "$1/addon.prop" > $T/addon.prop 2>/dev/null; head -c 16384 "$1/addon.prop.asc" > $T/addon.prop.asc 2>/dev/null
        size=$(stat -c %s "$1/addon.img" 2>/dev/null)
    else
        /system/bin/unzip -p "$1" addon.prop 2>/dev/null | head -c 16384 > $T/addon.prop
        [ -s $T/addon.prop ] || return 1
        /system/bin/unzip -p "$1" addon.prop.asc 2>/dev/null | head -c 16384 > $T/addon.prop.asc
        size=$(/system/bin/unzip -l "$1" addon.img 2>/dev/null | awk '$4 == "addon.img" {print $1; exit}')
    fi
    grep -q '^addon=' $T/addon.prop && grep -q '^id=' $T/addon.prop
}
case $1 in
look)
    trap 'rm -rf $T' EXIT
    open_it "$2" || exit 1
    signature
    for k in id name version versionCode author description rights memory start; do echo "$k=$(val $k | cut -c1-200)"; done
    echo "signature=$sig"; echo "signer=$signer"; echo "size=${size:-0}"
    no=$(why_not); [ "${size:-0}" -gt 0 ] || no=${no:-"its image is missing"}
    [ $sig != bad ] || no="its signature does not fit: it is damaged, or somebody changed it"
    [ -z "$no" ] || echo "no=$no" ;;
start)
    d=$2; frame=$3; folder=$4; shift 4; trap 'rm -rf $T' EXIT
    open_it "$d" || { echo "not a plugin: $d" >&2; exit 1; }
    signature; no=$(why_not); [ $sig != bad ] || no="its signature does not fit"
    [ ! -e "$d/disable" ] || no="it is switched off"
    [ -z "$no" ] || { echo "not started: $no" >&2; exit 1; }
    id=$(val id); start=$(val start); rights=$(val rights | tr -d ' '); mem=$(val memory); want=$(val sha256)
    # a copy in memory is checked and run: what is checked is what runs, and no storage is kept busy by it
    img=/tmp/.rb-addon-$id.img; rm -f "$img"
    [ "$((${size:-0} / 1024))" -lt "$(awk '/^MemAvailable/ {print int($2 / 2)}' /proc/meminfo)" ] || { echo "not started: too little memory is free" >&2; exit 1; }
    cat "$d/addon.img" > "$img" && [ "$(sha256sum "$img" | cut -d' ' -f1)" = "$want" ] || { rm -f "$img"; echo "not started: its files are damaged: install it again" >&2; exit 1; }
    [ -n "$mem" ] || mem=$(awk '/^MemTotal/ {print int($2 / 2048)}' /proc/meminfo)
    rm -rf $T; trap - EXIT
    case ",$rights," in *,report,*) mkdir -p /tmp/rb-report; chmod 755 /tmp/rb-report ;; esac
    exec $B/rb-addon "$id" "$img" "$start" "$rights" "$mem" "$frame" "$folder" "$@" ;;
*) sed -n 's/^#   //p' "$0"; exit 2 ;;
esac
