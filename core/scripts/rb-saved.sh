#!/system/bin/sh
[ $((2147483647 + 1)) -gt 0 ] || { [ -x /rb/bin/busybox ] && exec /rb/bin/busybox sh "$0" "$@"; }
# rb-saved.sh: the files of a deleted system stay readable. An encrypted data partition opens only with the keys its
# Android's own Keymaster stack unwraps, and that stack goes with the system. So before a system is deleted, the keys
# the unlock gave the kernel are kept here, on the phone: from then on whoever holds the phone can read those files
# (the screen says so before). They go when the partition is formatted or a new system uses it.
#   rb-saved.sh can <partition>          its files are open now and can be kept: 0, else the reason
#   rb-saved.sh keep <partition> <name>  the keys of the open partition into $OPEN/<partition> (one that is not
#                                        encrypted needs none: only the system's name is kept, so that it is found again)
#   rb-saved.sh list                     the partitions with kept files
#   rb-saved.sh open <partition>         mount it, with its kept keys if it has any
#   rb-saved.sh drop <partition>
# The keys are never printed, logged or put on a command line; the folder is root's alone.
OPEN=/cache/robustboot/open; RAM=/tmp/.rb-keys; U=/rb/unlock; BB=/rb/bin/busybox
. /system/bin/rb-kernel.sh
p=$2; where() { [ "$1" = userdata ] && echo /data || echo /mnt/rbos/$1; }
case $1 in list) ;; *) case $p in ''|*[!A-Za-z0-9_.-]*|.*) echo "not a partition name"; exit 2 ;; esac ;; esac
m=$(where "$p"); d=/dev/block/by-name/$p
[ "$p" = userdata ] && locked=/tmp/rb-data-locked || locked=/tmp/rb-data-locked.$p
src() { awk -v m="$m" '$2 == m {s = $1} END {print s}' /proc/mounts; }
encrypted() { case $(cat /sys/class/block/$(basename "$(src)")/dm/name 2>/dev/null) in rbdata*) return 0 ;; esac; return 1; }
same_fs() { [ -n "$($BB blkid $1 2>/dev/null | grep TYPE=)" ]; }
can() {
    [ -n "$(src)" ] || { echo "its data is not open"; return 1; }
    [ ! -s $locked ] || { echo "its files are locked"; return 1; }
    encrypted || return 0
    [ -s $RAM/$p/md ] && [ -s $RAM/$p/mnt ] || [ -s $OPEN/$p/md ] || { echo "its keys are not known: unlock it again"; return 1; }
}
case $1 in
can) can ;;
keep)
    can || exit 1
    if ! encrypted; then
        grep -q ' /cache ' /proc/mounts || { echo "/cache is not mounted"; exit 1; }
        umask 077; rm -rf $OPEN/$p; mkdir -p $OPEN/$p && chmod 700 $OPEN && echo "$3" > $OPEN/$p/name && : > $OPEN/$p/plain && sync ||
            { rm -rf $OPEN/$p; echo "cannot write to /cache"; exit 1; }
        exit 0
    fi
    [ -s $RAM/$p/md ] || exit 0   # it was opened with kept keys already
    grep -q ' /cache ' /proc/mounts || { echo "/cache is not mounted"; exit 1; }
    umask 077; rm -rf $OPEN/$p.new; mkdir -p $OPEN/$p.new && chmod 700 $OPEN $OPEN/$p.new &&
        cp $RAM/$p/* $OPEN/$p.new/ && echo "$3" > $OPEN/$p.new/name && sync || { rm -rf $OPEN/$p.new; echo "cannot write to /cache"; exit 1; }
    echo 3 > /proc/sys/vm/drop_caches
    for f in $RAM/$p/*; do cmp -s $f $OPEN/$p.new/${f##*/} || { rm -rf $OPEN/$p.new; echo "the kept keys do not read back"; exit 1; }; done
    # the folder with the user's files needs a key: it must be one of the kept ones
    id=$($U/rb-fskey policy $m/media/0 2>/dev/null)
    [ -z "$id" ] || [ -s $OPEN/$p.new/fs-$id ] || { rm -rf $OPEN/$p.new; echo "the key of its files is missing"; exit 1; }
    rm -rf $OPEN/$p; mv $OPEN/$p.new $OPEN/$p && sync ;;
list) for k in $OPEN/*/; do k=${k%/}; if [ -s "$k/md" ] || [ -e "$k/plain" ]; then echo "${k##*/}"; fi; done; exit 0 ;;
open)
    k=$OPEN/$p; [ -s $k/md ] || [ -e $k/plain ] || { echo "no kept keys"; exit 1; }
    [ -z "$(src)" ] || { cat $k/name 2>/dev/null; exit 0; }
    [ -e $d ] || { echo "there is no partition $p"; exit 1; }
    if [ -e $k/plain ]; then
        same_fs $d || { rm -rf $k; sync; echo "it was erased since"; exit 3; }
        mkdir -p $m; mount -t $($BB blkid $d | sed 's/.* TYPE="\([^"]*\)".*/\1/') -o nosuid,nodev,noatime $d $m || { echo "it does not mount"; exit 1; }
        cat $k/name 2>/dev/null; exit 0
    fi
    # a plain file system on it: it was formatted since
    same_fs $d && { rm -rf $k; sync; echo "it was formatted since"; exit 3; }
    n=rbdata; [ "$p" = userdata ] || n=rbdata-$p
    ro=""; [ "$(k_unlock_mode)" = rw ] || ro=ro
    $U/rb-dmkey unmap $n 2>/dev/null
    node=$($U/rb-dmkey map $n $d $k/md $ro 2>/dev/null); [ -n "$node" ] || { echo "it cannot be mapped"; exit 1; }
    i=0; while [ ! -b "$node" ] && [ $i -lt 50 ]; do i=$((i + 1)); $BB usleep 100000; done
    read -r t o < $k/mnt
    case $t in f2fs) r=norecovery ;; *) r=noload ;; esac
    [ -z "$ro" ] || o=ro,inlinecrypt,$r
    mkdir -p $m
    mount -t $t -o "$o" $node $m || { $U/rb-dmkey unmap $n; echo "no file system opens with the kept key"; exit 1; }
    for f in $k/fs-*; do [ -s $f ] && $U/rb-fskey add $m $f >/dev/null 2>&1; done
    rm -f $locked; echo "$(cat $k/name 2>/dev/null)" ;;
drop) [ "$p" != userdata ] || rm -f /tmp/rb-data-saved
    [ ! -e $OPEN/$p ] && [ ! -e $RAM/$p ] || { rm -rf $OPEN/$p $RAM/$p; sync; } ;;
*) sed -n 3,14p "$0"; exit 2 ;;
esac
