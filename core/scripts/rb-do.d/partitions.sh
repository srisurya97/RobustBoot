# Part of rb-do.sh, which reads it: the partition table.
# ---- partitioning (multi-boot): shrink one partition and add new ones right after it ----
# Plan file (rb-ui writes it, one item per line):
#   disk=<mmcblk0|mmcblk1>
#   shrink=<name> <new bytes> <fs after: f2fs-android|f2fs|ext4|vfat|exfat|keep-none>
#   new=<name> <bytes> <fs: f2fs-android|f2fs|ext4|vfat|exfat|none> [role] [after=<partition>]
#                                     (in order, after the shrunk partition; after=: right after that one)
# The table is saved first (sgdisk --backup, /cache/robustboot/gpt/). Only the shrunk entry's end and the new entries
# change: every other entry is compared byte for byte before and after. The kernel is told without a restart.
# The shrunk partition is formatted (its old filesystem would claim the old size); userdata also loses its
# encryption key, as in a factory reset. All formats are quick (no discard).
SGD=$B/sgdisk
gpt_entries() {   # disk -> one line per table entry: "<index> <128 bytes in hex>"
    $BB dd if=$1 bs=512 skip=1 count=1 2>/dev/null > /tmp/rb-gpt.hdr
    [ "$($BB head -c 8 /tmp/rb-gpt.hdr)" = "EFI PART" ] || return 1
    lba=$($BB od -An -tu4 -j 72 -N 4 /tmp/rb-gpt.hdr | tr -d ' ')
    n=$($BB od -An -tu4 -j 80 -N 4 /tmp/rb-gpt.hdr | tr -d ' ')
    [ "${n:-0}" -gt 0 ] && [ "${lba:-0}" -gt 1 ] || return 1
    $BB dd if=$1 bs=512 skip=$lba count=$(( (n * 128 + 511) / 512 )) 2>/dev/null | $BB head -c $((n * 128)) |
        $BB hexdump -v -e '128/1 "%02x" "\n"' | $BB awk '{print NR, $0}'
}
gpt_free_first() { awk '$2 ~ /^0+$/ {print $1; exit}' $1; }   # gpt_entries' output -> the first empty entry
gpt_changed() {   # disk "<numbers that may change>": why the table there, compared with /tmp/rb-gpt.before, is not right ("" = it is)
    $SGD -v $1 2>&1 | tee -a $LOG | grep -q "No problems found" || { echo "it does not verify"; return; }
    gpt_entries $1 > /tmp/rb-gpt.after || { echo "it cannot be read"; return; }
    [ "$(wc -l < /tmp/rb-gpt.after)" = "$(wc -l < /tmp/rb-gpt.before)" ] || { echo "it has a different size"; return; }
    _c=$(awk -v ok=" $(echo $2) " 'NR == FNR {b[$1] = $2; next} b[$1] != $2 && !index(ok, " " $1 " ") {print $1; exit}' /tmp/rb-gpt.before /tmp/rb-gpt.after)
    [ -z "$_c" ] || { echo "entry $_c changed"; return; }
    # boot stages stop reading at the first empty entry (see part_delete): none may appear before a used one
    _h=$(awk '$2 ~ /^0+$/ {if (!h) h = $1; next} h {print h; exit}' /tmp/rb-gpt.after); _f=$(gpt_free_first /tmp/rb-gpt.before)
    [ -z "$_h" ] || [ $_h -ge ${_f:-9999} ] || [ -z "$(boot_disk $1)" ] || echo "entry $_h would be empty, in the middle"
}
boot_disk() {   # disk: "1" when the phone starts from it (it holds a protected partition)
    case $1 in /tmp/*) echo $GPT_BOOT; return ;; esac
    for _p in /sys/class/block/${1##*/}*/partition; do
        [ -e "$_p" ] && [ "$(class_of "$(name_of /dev/block/$(basename $(dirname $_p)))")" = protected ] && { echo 1; return; }
    done
}
gpt_save() {   # disk file: its table into the file, its entries into /tmp/rb-gpt.before; a copy on the SD card, for a phone that does not start
    mkdir -p ${2%/*}
    run $SGD --backup=$2 $1 || fail "cannot save the table"
    gpt_entries $1 > /tmp/rb-gpt.before || fail "cannot read the partition table entries"
    _sd=$(sed -n 's/^STORAGE_SD=//p' /rb/device.env | tr -d '"')
    [ -n "$_sd" ] && grep -q " $_sd [a-z0-9]* rw" /proc/mounts || return 0
    mkdir -p $_sd/RobustBoot-tables 2>>$LOG && cp $2 $_sd/RobustBoot-tables/ 2>>$LOG && sync || echo "no copy of the table on the SD card" >> $LOG
}
# Every change of a table goes through here: tried on a copy first; written; read back; put back if it is not right.
gpt_write() {   # disk saved-table "<numbers that may change>" sgdisk's words...
    _gd=$1 _gs=$2 _gn=$3; shift 3
    GPT_BOOT=$(boot_disk $_gd); _try=/tmp/rb-gpt.try; rm -f $_try
    $BB truncate -s $(size_of $_gd) $_try && run $SGD --load-backup=$_gs $_try || { rm -f $_try; fail "cannot try the change on a copy: nothing was written"; }
    run $SGD "$@" $_try || { rm -f $_try; fail "sgdisk refused the change: nothing was written"; }
    _w=$(gpt_changed $_try "$_gn"); rm -f $_try
    [ -z "$_w" ] || fail "tried on a copy, the new table is not right ($_w): nothing was written"
    run $SGD "$@" $_gd; _r=$?; sync
    _w=$(gpt_changed $_gd "$_gn"); [ $_r = 0 ] || _w=${_w:-"sgdisk reported an error"}
    [ -n "$_w" ] || return 0
    say "step Putting the old partition table back"
    for _t in 1 2 3; do
        run $SGD --load-backup=$_gs $_gd; sync
        gpt_entries $_gd > /tmp/rb-gpt.after && cmp -s /tmp/rb-gpt.before /tmp/rb-gpt.after && $SGD -v $_gd | grep -q "No problems found" &&
            fail "the new table was not right ($_w): the old one is back, nothing was lost"
    done
    fail "DO NOT RESTART OR SWITCH OFF: the partition table is damaged ($_w) and the old one could not be put back. It is saved in $_gs"
}
entry_args() {   # disk number new-number [first last]: sgdisk's words that write this entry again, with its type, id and name
    _ei=$($SGD -i $2 $1)
    _es=${4:-$(echo "$_ei" | sed -n 's/^First sector: \([0-9]*\).*/\1/p')}; _ee=${5:-$(echo "$_ei" | sed -n 's/^Last sector: \([0-9]*\).*/\1/p')}
    _et=$(echo "$_ei" | sed -n 's/^Partition GUID code: \([^ ]*\).*/\1/p'); _eu=$(echo "$_ei" | sed -n 's/^Partition unique GUID: \([^ ]*\).*/\1/p')
    _en=$(echo "$_ei" | sed -n "s/^Partition name: '\(.*\)'\$/\1/p"); _ea=$(echo "$_ei" | sed -n 's/^Attribute flags: \([0-9a-fA-F]*\).*/\1/p')
    [ -n "$_es" ] && [ -n "$_ee" ] && [ -n "$_et" ] && [ -n "$_eu" ] || fail "cannot read entry $2 of the table"
    [ "$_ea" = 0000000000000000 ] || fail "$_en has attribute flags $_ea: not handled"
    case $_en in ""|*[!A-Za-z0-9_-]*) fail "entry $2 has no plain name: not handled" ;; esac
    echo "-n $3:$_es:$_ee -t $3:$_et -u $3:$_eu -c $3:$_en"
}
events_done() {   # the kernel's events up to now are dealt with (rb-hotplug.sh, one after the other): the one for a
    # removed partition also removes the name that led to it, and must not meet the same name given anew
    [ -s /tmp/rb-hotplug.seq ] || return 0
    _ew=$(cat /sys/kernel/uevent_seqnum 2>/dev/null) || return 0
    for _ei in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25; do
        [ "$(cat /tmp/rb-hotplug.seq)" -ge "$_ew" ] 2>/dev/null && return 0; sleep 0.2
    done
    echo "events_done: still at $(cat /tmp/rb-hotplug.seq) of $_ew after 5 s" >> $LOG
}
kernel_add() {   # disk number name: the kernel hears of this entry; its place is checked against the table, its name linked
    case $1 in *[0-9]) _kb=${1}p$2 ;; *) _kb=$1$2 ;; esac
    [ -e /sys/class/block/$_kb ] || run $B/partx -a --nr $2 /dev/block/$1
    # the node must be this entry's: one that had the number before may still be there for a moment
    _kd=$(tr ':' ' ' < /sys/class/block/$_kb/dev 2>/dev/null); _kd=$(printf '%x %x' $_kd)
    for _ki in 1 2 3 4 5 6 7 8 9 10; do [ "$($BB stat -L -c '%t %T' /dev/block/$_kb 2>/dev/null)" = "$_kd" ] && break; sleep 0.5; done
    [ -b /dev/block/$_kb ] && [ "$($BB stat -L -c '%t %T' /dev/block/$_kb)" = "$_kd" ] || fail "no device $_kb"
    _ks=$($SGD -i $2 /dev/block/$1 | sed -n 's/^First sector: \([0-9]*\).*/\1/p') _kz=$($SGD -i $2 /dev/block/$1 | sed -n 's/^Partition size: \([0-9]*\).*/\1/p')
    [ "$(cat /sys/class/block/$_kb/start)" = "$_ks" ] && [ "$(cat /sys/class/block/$_kb/size)" = "$_kz" ] ||
        fail "the kernel sees $_kb at another place than the table"
    # added by partx, a partition has no name until the next start (the kernel's call carries none): the place
    # was checked against the table above; a different name would be another partition
    _kn=$(sed -n 's/^PARTNAME=//p' /sys/class/block/$_kb/uevent); [ -z "$_kn" ] || [ "$_kn" = "$3" ] || fail "$_kb is named $_kn, not $3"
    [ "$(blk $BYNAME/$3 2>/dev/null)" = /dev/block/$_kb ] || ln -sfn /dev/block/$_kb $BYNAME/$3
}
fs_format() {   # device fs: none = only the first MiB zeroed (no stale filesystem is found there)
    case $2 in
    none) saved_drop $1; $BB dd if=/dev/zero of=$1 bs=1048576 count=1 conv=fsync 2>>$LOG || fail "cannot clear $1" ;;
    *) mkfs_on $1 $2 || fail "mkfs $2 failed on $1" ;;
    esac
}
# /metadata on this layout is a named partition (oem). One without a file system holds no key: nothing to remove. One
# that does not mount stops a wipe before it begins: data erased and its old key kept is a phone that does not start
meta_check() {
    _md=$(dev_of oem) && [ -n "$(fs_of $_md)" ] && ! grep -q " /metadata " /proc/mounts || return 0
    _mm=/tmp/rb-meta.$$; mkdir -p $_mm
    # not replaying its journal: the partition is read-only in the kernel, and a system that stopped halfway leaves one
    # to replay ("Read-only file system": ugg, 2026-12-27)
    case $(fs_of $_md) in ext4) _mo=ro,noload ;; f2fs) _mo=ro,norecovery ;; *) _mo=ro ;; esac
    run mount -t $(fs_of $_md) -o $_mo $_md $_mm || { rmdir $_mm; fail "/metadata (oem) does not mount, and it holds the data's key: nothing was erased"; }
    run umount $_mm; rmdir $_mm
}
remove_meta_key() {   # /metadata's vold key folder (userdata's encryption key), as a factory reset does
    md=$(dev_of oem) && [ -n "$(fs_of $md)" ] || return 0
    mm=/tmp/rb-meta.$$; mkdir -p $mm
    # /metadata's partition is read-only in the kernel (identity, rb-part-class.sh): a factory reset deletes the old
    # key folder there, so it is writable for this step; rb-do puts the guard back when it ends
    $BB blockdev --setrw $md
    if grep -q " /metadata " /proc/mounts; then mm=/metadata; else run mount -t $(fs_of $md) $md $mm || fail "cannot mount /metadata"; fi
    run rm -rf $mm/vold/metadata_encryption $mm/vold/checkpoint
    [ "$mm" = /metadata ] || { run umount $mm; rmdir $mm; }
}
part_delete() {   # disk item name...: the item's own partitions out of the table, the space left unallocated.
    # Another item's partition is never removed. The table before is saved; afterwards every other entry is
    # compared byte for byte.
    disk=$1 _owner=$2; shift 2; dels="$*"; dk=/dev/block/$disk
    dnums=""
    for dn in $dels; do
        dd_=$(dev_of $dn) || fail "no partition $dn"
        case $dd_ in ${dk}p*|${dk}[0-9]*) ;; *) fail "$dn is not on $disk" ;; esac
        guard $dd_
        for it in $ITEMS/*/item; do   # another system's partition is never removed
            [ -f "$it" ] || continue
            iid=$(basename $(dirname $it)); [ "$iid" = "$_owner" ] && continue
            sed -n 's/^uses=//p' $it | tr ',' '\n' | grep -q "^$dn:" && fail "$dn is used by $(sed -n 's/^name=//p' $it) too: not removed"
        done
        unmount_dev $dd_; [ -z "$(mounts_of $dd_)" ] || fail "$dn is still mounted"
        dnums="$dnums $(cat /sys/class/block/$(basename $dd_)/partition)"
    done
    # A disk the phone starts from (it holds a protected partition: the eMMC) must keep its table without holes:
    # Qualcomm's boot stages (sbl1, the bootloader) stop reading the table at the first empty entry, so every
    # partition after it would vanish and the phone would not start (santoni, 2026-12-16). The entries after a removed
    # one move up in the table to close it: only the number changes, not the place on the disk. Only partitions
    # RobustBoot made move (systems find them by name); the phone's own keep their numbers.
    moved="" margs="" mnew=""
    if [ -n "$(boot_disk $dk)" ]; then
        dfirst=$(echo $dnums | tr ' ' '\n' | sort -n | head -1); slot=$dfirst
        for pno in $($SGD -p $dk | awk -v f=$dfirst '$1 ~ /^[0-9]+$/ && $1 > f {print $1}' | sort -n); do
            case " $dnums " in *" $pno "*) continue ;; esac
            case $disk in *[0-9]) md_=/dev/block/${disk}p$pno ;; *) md_=/dev/block/$disk$pno ;; esac
            mn_=$(name_of $md_)
            [ -n "$mn_" ] && grep -qsx "$mn_" $MADE && [ "$(class_of "$mn_")" = other ] ||
                fail "the phone starts from $disk, and ${mn_:-entry $pno} comes after it in the table: removing it would leave a gap there, at which the boot stages stop reading. Not removed: format it instead"
            ea_=$(entry_args $dk $pno $slot) || exit 1
            moved="$moved $pno" margs="$margs $ea_" mnew="$mnew $slot:$pno:$mn_"; slot=$((slot + 1))
        done
        for x in $mnew; do   # nothing changes before all of them are free
            md_=$(dev_of ${x##*:}); unmount_dev $md_; [ -z "$(mounts_of $md_)" ] || fail "${x##*:} is still mounted"
        done
    fi
    dmax=$($SGD -p $dk | sed -n 's/.*holds up to \([0-9]*\) entries.*/\1/p')
    dsnap=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S)-before-delete.gpt
    gpt_save $dk $dsnap
    dargs=""; for n in $dnums $moved; do dargs="$dargs -d $n"; done
    gpt_write $dk $dsnap "$dnums $moved" $dargs $margs
    n=$(($(awk '$2 !~ /^0+$/' /tmp/rb-gpt.after | wc -l) - $(echo $moved | wc -w)))   # those in use
    for x in $mnew; do   # a moved one: the same 128 bytes under its new number
        r_=${x#*:}
        [ "$(sed -n "${x%%:*}p" /tmp/rb-gpt.after | cut -d' ' -f2)" = "$(sed -n "${r_%%:*}p" /tmp/rb-gpt.before | cut -d' ' -f2)" ] ||
            fail "${x##*:} changed as it moved in the table (saved table: $dsnap)"
    done
    for dno in $dnums $moved; do run $B/partx -d --nr $dno $dk; done
    events_done
    for dn in $dels; do
        rm -f $BYNAME/$dn; [ -f $MADE ] && sed -i "/^$dn\$/d" $MADE
        sh /system/bin/rb-saved.sh drop $dn   # files kept in it are gone with it: Storage does not list them
        [ ! -f /tmp/rb-osdata ] || sed -i "/^$dn|/d" /tmp/rb-osdata
    done
    for x in $mnew; do kernel_add $disk ${x%%:*} ${x##*:}; done
    [ -z "$mnew" ] || say "ok moved up in the table, not on the disk:$(for x in $mnew; do printf ' %s' ${x##*:}; done)"
    say "ok removed:$(for dn in $dels; do printf ' %s' $dn; done); the other $n entries unchanged; saved $dsnap"
}
part_apply() {   # the plan's partition changes (without title / done: op_install_item uses it too)
    # Where the new partitions go: after the shrunk partition (shrink=), else in the largest unallocated region; fresh=1
    # first makes a new, empty table (only on a disk with no protected or identity partition: an SD card or USB).
    plan=$1
    [ -r "$plan" ] || fail "no plan $plan"
    disk=$(sed -n 's/^disk=//p' $plan); dk=/dev/block/$disk
    case $disk in mmcblk[0-9]|sd[a-z]) ;; loop[0-9]*) [ "$RB_TEST" = 1 ] || fail "unknown disk $disk" ;; *) fail "unknown disk $disk" ;; esac
    [ -b $dk ] || fail "no disk $dk"
    # the package being installed must not be on a partition this erases (a new table, a removed partition, a
    # shrunk one that is formatted): it would be gone halfway (and all the other files there with it)
    _er=""; [ "$(plan_get fresh $plan)" = 1 ] && _er="$dk"
    for _x in $(sed -n 's/^delete=//p' $plan); do _er="$_er $(dev_of $_x)"; done
    while read -r _x _b _f; do case $_f in keep|keep-none) ;; *) _er="$_er $(dev_of $_x)" ;; esac; done <<EOF
$(sed -n 's/^shrink=//p' $plan)
EOF
    sed -n 's/^zip=//p; s/^pkg=//p' $plan | while IFS= read -r _pf; do
        [ -e "$_pf" ] || continue
        _pd=$(blk "$($BB df -P "$_pf" 2>/dev/null | awk 'NR == 2 {print $1}')")
        for _e in $_er; do
            case "$_pd" in "$_e"|"$_e"p[0-9]*|"$_e"[0-9]*)
                echo "$(basename "$_pf") is on $(name_of $_pd || echo $_pd), which this would erase: move it to another storage first (Files)" > /tmp/rb-pkg.why ;;
            esac
        done
    done
    [ -s /tmp/rb-pkg.why ] && { _w=$(cat /tmp/rb-pkg.why); rm -f /tmp/rb-pkg.why; fail "$_w"; }
    al=2048   # 1 MiB
    fresh=$(plan_get fresh $plan)
    if [ "$fresh" = 1 ]; then
        for pp in /sys/class/block/${disk}*/partition; do
            [ -e "$pp" ] || continue
            pn=$(name_of /dev/block/$(basename $(dirname $pp)))
            [ "$(class_of "$pn")" = other ] || fail "$disk holds $pn: a new table is refused on this disk"
        done
        say "step New partition table on $disk"
        for pp in /sys/class/block/${disk}*/partition; do [ -e "$pp" ] && unmount_dev /dev/block/$(basename $(dirname $pp)); done
        mkdir -p /cache/robustboot/gpt
        $SGD -p $dk >/dev/null 2>&1 && run $SGD --backup=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S).gpt $dk
        run $SGD -Z $dk >/dev/null 2>&1
        run $SGD -o $dk || fail "cannot make a new table on $disk"
        run $B/partx -d $dk
        for l in $BYNAME/*; do   # names of the partitions that went with the old table
            case "$(readlink $l)" in */$disk[0-9]*|*/${disk}p[0-9]*) rm -f $l ;; esac
        done
        say "ok empty GPT on $disk ($(( $(size_of $dk) / 1048576 )) MiB)"
    fi
    # delete=<name>: a system's own partitions, removed first so new ones can be made in their place (replacing
    # that system). Written as its own table change, checked entry by entry; the table before is saved.
    dels=$(sed -n 's/^delete=//p' $plan)
    [ -n "$dels" ] && { say "step Removing the partitions it replaces"; part_delete $disk "$(plan_get item $plan)" $dels
        _gi=$(plan_get item $plan)   # its entry in the boot menu would start nothing from here on
        if [ -n "$_gi" ] && [ -f $ITEMS/$_gi/item ]; then for _gd in $dels; do
            sed -n 's/^uses=//p' $ITEMS/$_gi/item | tr ',' '\n' | grep -q "^$_gd:" || continue
            GONE=$(sed -n 's/^name=//p' $ITEMS/$_gi/item); rm -rf "${ITEMS:?}/${_gi:?}"; break
        done; fi; }
    # shrink=<name> <bytes> <fs|keep>: partitions made smaller (up to 4); each frees the space after it.
    # new=<name> <bytes|rest> <fs> [role] [after=<partition>]: made in the space right after that partition (its
    # shrunk end, or its end and the unallocated space after it), packed in plan order. Without after=: after the
    # (one) shrunk partition, or in the disk's largest unallocated space.
    used=" $($SGD -p $dk | awk '$1 ~ /^[0-9]+$/ {printf "%s ", $1}')"
    max=$($SGD -p $dk | sed -n 's/.*holds up to \([0-9]*\) entries.*/\1/p')
    [ -n "$max" ] || fail "$disk has no GPT partition table (a new one: fresh=1)"
    last=$($SGD -p $dk | sed -n 's/.*last usable sector is \([0-9]*\).*/\1/p')
    starts=$($SGD -p $dk | awk '$1 ~ /^[0-9]+$/ {print $2}')
    nsh=0 snums=" "
    sed -n 's/^shrink=//p' $plan > /tmp/rb-shrinks
    while read -r sn sbytes sfs; do
        [ -n "$sbytes" ] && [ -n "$sfs" ] || fail "bad shrink line"
        sd=$(dev_of $sn) || fail "no partition $sn"
        case $sd in ${dk}p*|${dk}[0-9]*) ;; *) fail "$sn is not on $disk" ;; esac
        guard $sd
        sb=$(basename $sd); snum=$(cat /sys/class/block/$sb/partition)
        case "$snums" in *" $snum "*) fail "$sn is shrunk twice in the plan" ;; esac
        sstart=$(cat /sys/class/block/$sb/start); ssize=$(cat /sys/class/block/$sb/size)
        newsec=$(( sbytes / 512 / al * al ))
        [ $newsec -ge $al ] && [ $newsec -le $ssize ] || fail "$sn: new size must be 1 MiB to its current size"
        nsh=$((nsh + 1)); snums="$snums$snum "
        [ $nsh -le 4 ] || fail "more than 4 partitions shrunk in one plan"
        eval "SN$nsh=\$sn SD$nsh=\$sd SB$nsh=\$sb SNUM$nsh=\$snum SST$nsh=\$sstart SSZ$nsh=\$ssize SNEW$nsh=\$newsec SFS$nsh=\$sfs"
    done < /tmp/rb-shrinks
    # the room after partition $1: from its (new) end to the next partition's start, or the last usable sector
    room_after() {
        _d=$(dev_of $1) || fail "no partition $1 (after=)"
        case $_d in ${dk}p*|${dk}[0-9]*) ;; *) fail "$1 is not on $disk" ;; esac
        _b=$(basename $_d); _st=$(cat /sys/class/block/$_b/start); _sz=$(cat /sys/class/block/$_b/size)
        _j=1; while [ $_j -le $nsh ]; do eval "[ \"\$SN$_j\" = $1 ] && _sz=\$SNEW$_j"; _j=$((_j + 1)); done
        rpos=$((_st + _sz)); rlim=$last
        for _s in $starts; do [ $_s -gt $_st ] && [ $_s -le $rlim ] && rlim=$((_s - 1)); done
    }
    if [ $nsh -ge 1 ]; then room_after $SN1; dpos=$rpos; dlim=$rlim
    else
        dpos=$($SGD -f $dk | tail -1); dlim=$($SGD -E $dk | tail -1)
    fi
    args="" news="" rooms=" " placed=""; free=1
    while read -r ln; do
        case "$ln" in new=*) ;; *) continue ;; esac
        set -- ${ln#new=}; pnm=$1; bytes=$2; fs=$3; aft=""
        for _a in $4 $5; do case $_a in after=*) aft=${_a#after=} ;; esac; done
        [ -n "$fs" ] || fail "plan line without a filesystem: $ln"
        echo "$pnm" | grep -qE '^[A-Za-z0-9_]{1,35}$' || fail "bad partition name: $pnm"
        [ -e $BYNAME/$pnm ] && fail "a partition named $pnm exists already"
        [ "$(class_of $pnm)" = other ] || fail "$pnm is a reserved name"
        if [ -n "$aft" ]; then
            echo "$aft" | grep -qE '^[A-Za-z0-9_]{1,35}$' || fail "bad after=: $aft"
            case "$rooms" in *" $aft "*) eval "pos=\$RP_$aft limit=\$RL_$aft" ;;
                *) room_after $aft; pos=$rpos; limit=$rlim; rooms="$rooms$aft " ;; esac
        else
            [ -n "$dpos$dlim" ] || fail "no unallocated space on $disk"
            pos=$dpos; limit=$dlim
        fi
        # the same unallocated space can be known by two names (after=, and the largest one): behind what this plan put there already
        for _a in $placed; do [ "${_a%:*}" -ge "${pos:-0}" ] && [ "${_a#*:}" -le "${limit:-0}" ] && pos=$((${_a#*:} + 1)); done
        case "$pos$limit" in *[!0-9]*|"") fail "no room for $pnm on $disk" ;; esac
        while case "$used" in *" $free "*) true ;; *) false ;; esac; do free=$((free + 1)); done
        [ $free -le $max ] || fail "the partition table of $disk is full: it can name $max partitions. Delete a system or a partition you do not need, or use one that is there"
        case $bytes in rest) sec=$(( (limit + 1 - (pos + al - 1) / al * al) / al * al )) ;;
                       *) sec=$(( (bytes / 512 + al - 1) / al * al )) ;; esac
        start=$(( (pos + al - 1) / al * al )); end=$((start + sec - 1))
        # a size planned to fill the room exactly can overrun it by the disk's own end (its backup table, 33 sectors)
        # and the alignment: under 4 MiB over, it is made that much smaller to fit
        if [ $end -gt $limit ] && [ $((end - limit)) -le 8192 ]; then
            sec=$(( (limit + 1 - start) / al * al )); end=$((start + sec - 1))
            say "ok $pnm made $(( sec / 2048 )) MiB, to fit the room"
        fi
        [ $sec -ge $al ] && [ $end -le $limit ] || fail "$pnm does not fit: needs up to sector $end, room up to $limit"
        args="$args -n $free:$start:$end -t $free:8300 -c $free:$pnm"
        news="$news $free:$pnm:$fs"; used="$used$free "
        if [ -n "$aft" ]; then eval "RP_$aft=$((end + 1)) RL_$aft=$limit"; else dpos=$((end + 1)); fi
        placed="$placed $start:$end"
    done < $plan
    [ -n "$news" ] || [ $nsh -gt 0 ] || fail "the plan changes no partition"
    shr=""; j=1; while [ $j -le $nsh ]; do eval "shr=\"\$shr\$SN$j: \$((SSZ$j / 2048)) MiB -> \$((SNEW$j / 2048)) MiB; \""; j=$((j + 1)); done
    say "ok ${shr}new:$(for x in $news; do printf ' %s' "${x#*:}"; done | sed 's/:[a-z0-9-]*//g')"

    say "step Saving the partition table"
    snap=/cache/robustboot/gpt/$disk-$(date +%Y%m%d-%H%M%S).gpt
    gpt_save $dk $snap
    [ "$(wc -l < /tmp/rb-gpt.before)" = "$max" ] || fail "read $(wc -l < /tmp/rb-gpt.before) table entries, the table holds $max"
    say "ok $snap"

    # each shrunk one: unmounted, and its filesystem made smaller first when its files are kept (all of them before
    # the table changes: a filesystem smaller than its partition is harmless if a later one fails)
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j sd=\$SD$j newsec=\$SNEW$j sfs=\$SFS$j"
        say "step Unmounting $sn"
        unmount_dev $sd
        [ -z "$(mounts_of $sd)" ] || fail "$sn is still mounted"
        say "ok"
        if [ "$sfs" = keep ]; then   # files kept: the filesystem is made smaller first (ext4 only: resize2fs)
            say "step Shrinking $sn's filesystem (files kept)"
            case $(fs_of $sd) in
            ext4)
                run $B/e2fsck -f -y $sd; [ $? -le 1 ] || fail "$sn has errors e2fsck could not fix"
                run $B/resize2fs $sd $((newsec / 2))K || fail "$sn's files do not fit in $((newsec / 2048)) MiB (nothing changed)"
                run $B/e2fsck -f -n $sd || fail "$sn does not check clean after shrinking" ;;
            f2fs)   # the kernel moves the blocks (mounted); an encrypted one (metadata encryption) does not mount here
                run $B/fsck.f2fs -f $sd || fail "$sn has errors"
                # the kernel resizes f2fs to whole sections only (EINVAL otherwise): a section is segments-per-section
                # x 2 MiB (fsck reports it). The filesystem ends at or before the partition's new end.
                sps=$($B/fsck.f2fs $sd 2>&1 | sed -n 's/.*Segments per section = \([0-9]*\).*/\1/p' | head -1)
                secs=$(( ${sps:-1} * 4096 )); fsec=$((newsec / secs * secs))
                say "ok its filesystem: $((fsec / 2048)) MiB (whole $(( secs / 2048 )) MiB sections)"
                fm=/tmp/rb-f2fs.$$; mkdir -p $fm
                run mount -t f2fs $sd $fm || fail "$sn does not mount (encrypted?): its files cannot be kept"
                # the kernel's cleaner moves blocks out of the cut-off end; it may need more than one pass (EAGAIN)
                for t in 1 2 3 4 5; do sync; run $RBLP f2fs-shrink $fm $((fsec * 512)); r=$?; [ $r = 0 ] && break; done
                run $BB umount $fm; rmdir $fm
                [ $r = 0 ] || fail "the kernel could not move $sn's blocks below $((newsec / 2048)) MiB (nothing changed; a smaller cut may work)"
                run $B/fsck.f2fs -f $sd || fail "$sn does not check clean after shrinking" ;;
            *) fail "$sn is $(fs_of $sd): its files can only be kept on ext4 or f2fs" ;;
            esac
            say "ok $((newsec / 2048)) MiB, checked"
        fi
        j=$((j + 1))
    done

    say "step Writing the partition table"
    sargs=""
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j snum=\$SNUM$j sstart=\$SST$j newsec=\$SNEW$j"
        tc=$($SGD -i $snum $dk | sed -n 's/^Partition GUID code: \([^ ]*\).*/\1/p')
        ug=$($SGD -i $snum $dk | sed -n 's/^Partition unique GUID: \([^ ]*\).*/\1/p')
        at=$($SGD -i $snum $dk | sed -n 's/^Attribute flags: \([0-9a-fA-F]*\).*/\1/p')
        [ "$at" = 0000000000000000 ] || fail "$sn has attribute flags $at: not handled"
        sargs="$sargs -d $snum -n $snum:$sstart:$((sstart + newsec - 1)) -t $snum:$tc -u $snum:$ug -c $snum:$sn"
        j=$((j + 1))
    done
    keep="$snums$(for x in $news; do printf '%s ' ${x%%:*}; done)"
    gpt_write $dk $snap "$keep" $sargs $args
    n=$((max - $(echo $snums $news | wc -w)))
    say "ok verified; the other $n entries are unchanged byte for byte"

    say "step Telling the kernel"
    # partx tells the kernel one entry at a time (the disk is in use: it cannot re-read the whole table). If the
    # kernel re-read it by itself (a disk nothing uses), the entries are there already: start and size decide.
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j sb=\$SB$j snum=\$SNUM$j sstart=\$SST$j newsec=\$SNEW$j"
        [ "$(cat /sys/class/block/$sb/size)" = $newsec ] || run $B/partx -u --nr $snum $dk
        [ "$(cat /sys/class/block/$sb/size)" = $newsec ] || fail "the kernel still sees $sn's old size"
        [ "$(cat /sys/class/block/$sb/start)" = $sstart ] || fail "the kernel sees $sn at another start"
        j=$((j + 1))
    done
    case $disk in *[0-9]) pfx=${disk}p ;; *) pfx=$disk ;; esac
    for x in $news; do
        num=${x%%:*}; r=${x#*:}; pnm=${r%%:*}
        # made by RobustBoot: removed again when its system is deleted. Noted before the kernel hears of it, or the write
        # guard (rb-hotplug.sh) takes it for an unknown one and the format is refused
        grep -qsx "$pnm" $MADE || echo $pnm >> $MADE
        MADE_NOW="$MADE_NOW $pnm" MADE_DISK=$disk
        kernel_add $disk $num $pnm
    done
    say "ok without a restart"

    say "step Formatting"
    fdone=""
    j=1
    while [ $j -le $nsh ]; do
        eval "sn=\$SN$j sd=\$SD$j sfs=\$SFS$j"
        case $sfs in keep|keep-none) ;; *) fs_format $sd $sfs; [ "$sn" = userdata ] && remove_meta_key ;; esac
        fdone="$fdone$sn ($sfs), "
        j=$((j + 1))
    done
    for x in $news; do num=${x%%:*}; r=${x#*:}; fs_format /dev/block/$pfx$num ${r#*:}; done
    say "ok $fdone$(for x in $news; do r=${x#*:}; printf '%s (%s) ' ${r%%:*} ${r#*:}; done)"
    PART_SNAP=$snap
}
op_partition() { say "title Partitions"; part_apply "$1"; say "done partitions made; the old table is saved in $PART_SNAP"; }
op_part_delete() {   # name: one partition out of the table, its space left unallocated (Partitions screen)
    # Not a critical or identity one, not one a system uses, and on a disk with the phone's own partitions (the
    # internal eMMC: the bootloader knows them by name) only one RobustBoot made.
    pn=$1; d=$(dev_of $pn) || fail "no partition $pn"
    say "title Unallocate $pn"; self_part "$pn" table
    [ "$pn" = cache ] && fail "cache holds RobustBoot's systems list and settings: it stays"
    [ "$(class_of $pn)" = other ] || fail "$pn is critical: the phone needs it"
    for it in $ITEMS/*/item; do
        [ -f "$it" ] && sed -n 's/^uses=//p' $it | tr ',' '\n' | grep -q "^$pn:" &&
            fail "$(sed -n 's/^name=//p' $it) uses $pn: delete that system instead"
    done
    grep -E "^keep[[:space:]]" $PCONF | tr ' \t' '\n\n' | grep -qx "$pn" && fail "$pn holds firmware the phone needs to run: it stays (it can be formatted or flashed)"
    disk=$(disk_of $d)
    say "step Removing $pn"
    part_delete $disk "" $pn
    [ -z "$mnew" ] || { end=""; reopen_moved; }
    say "done $pn is gone; its space is unallocated"
}

