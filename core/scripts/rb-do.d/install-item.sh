# Part of rb-do.sh, which reads it: a zip into partitions of its own.
# ---- install a zip as a new boot item, into its own partitions ----
# Plan file: as for partition (disk=, shrink=, new=... with a 4th field, the role: sys, data or meta), plus
#   zip=<path>   item=<id>   name=<display name>
# The new= lines may be left out when the partitions exist already (installing again into the same item).
# How: the zip's installer is run as written, but in a mount namespace of its own whose /dev/block/by-name points
# "system" at a window of the new super partition (a loop device), "cust" (the layout's second block device, if any)
# at a second window after it, and "boot" at a file. Afterwards the layout is made one block device (rb-lp flatten),
# so the new system needs nothing outside its own partition. Its fstab (boot ramdisk and vendor) is changed to use
# the item's data and metadata partitions; its command line names its super partition.
RBLP=${RBLP:-$B/rb-lp}
plan_get() { sed -n "s/^$1=//p" "$2" | head -1; }
# ext4 checked read-only. One finding is accepted: "Padding at end of inode bitmap is not set", left by Android's
# make_ext4fs in the system images of Android 7 and older (cosmetic: e2fsck would only set those bits). Any other
# finding fails.
ext4_check() {
    echo "+ $B/e2fsck -fn $1" >> $LOG
    _o=$($B/e2fsck -fn "$1" 2>&1); _c=$?
    echo "$_o" >> $LOG
    [ $_c = 0 ] && return 0
    [ $_c = 4 ] || return 1
    _f=$(echo "$_o" | grep -E "[?] no\$" | grep -vF "Padding at end of inode bitmap is not set. Fix? no")
    [ -z "$_f" ] && echo "$_o" | grep -q "^Padding at end of inode bitmap is not set" || return 1
    say "ok $(basename "$1"): checked; only the inode bitmap's end padding is unset (made by Android's make_ext4fs: harmless)"
}
fstab_dev() {   # fstab mountpoint -> the by-name partition mounted there ("" if none or not by name)
    awk -v m="$2" '$1 !~ /^#/ && $2 == m {print $1; exit}' "$1" | sed -n 's#^/dev/block/\(.*/\)\{0,1\}by-name/##p'
}
fstab_patch() {   # in out data meta: the partitions at /data and /metadata replaced by the item's, same length
    # (the name is space padded: fstab fields are whitespace separated), so files stored in place can be patched
    _fi=$1; _fo=$2; cp "$_fi" "$_fo"
    for _fm in /data:$3 /metadata:$4; do
        _fp=${_fm%%:*}; _fn=${_fm#*:}; _fd=$(fstab_dev "$_fi" $_fp)
        [ -n "$_fd" ] || { [ $_fp = /metadata ] && continue; fail "the fstab mounts no by-name partition at $_fp"; }
        [ ${#_fn} -le ${#_fd} ] || fail "$_fn is longer than $_fd: the name must fit in place"
        _fpad=$(printf "%-${#_fd}s" "$_fn")
        sed -i "s#^\(/dev/block/\([^ \t]*/\)\{0,1\}by-name/\)$_fd\([[:space:]]\)#\1$_fpad\3#" "$_fo"
    done
    [ "$(stat -c %s "$_fi")" = "$(stat -c %s "$_fo")" ] || fail "the patched fstab changed length"
    [ "$(fstab_dev "$_fo" /data)" = "$3" ] || fail "fstab: /data does not point at $3 after the patch"
}
ramdisk_of() {   # boot image (header v0), out: its ramdisk, decompressed (gzip, lz4 or none)
    _ri=$1
    [ "$($BB head -c 8 $_ri)" = "ANDROID!" ] && [ "$(u32 $_ri 40)" = 0 ] || fail "the boot image is not header v0: not handled"
    _rks=$(u32 $_ri 8); _rrs=$(u32 $_ri 16); _rps=$(u32 $_ri 36)
    $BB dd if=$_ri bs=$_rps skip=$((1 + (_rks + _rps - 1) / _rps)) count=$(( (_rrs + _rps - 1) / _rps )) 2>/dev/null |
        $BB dd bs=1048576 count=$_rrs iflag=count_bytes,fullblock 2>/dev/null > $2.c
    case "$($BB head -c 4 $2.c | $BB hexdump -v -e '4/1 "%02x"')" in
    1f8b*) $BB gunzip -c $2.c > $2 ;;
    02214c18|04224d18) $B/lz4 -dc $2.c > $2 2>/dev/null ;;
    303730*) cp $2.c $2 ;;
    *) fail "the ramdisk is in a format not handled" ;;
    esac
    rm -f $2.c
}
ramdisk_fstab() {   # boot image, dir: its first-stage fstab (fstab.<androidboot.hardware>) extracted there; prints the name
    _hw=$(img_cmdline $1 | tr ' ' '\n' | sed -n 's/^androidboot.hardware=//p')
    ramdisk_of $1 $2/rd.cpio
    _fs=""
    for _c in fstab.${_hw:-none} $( (cd $2 && $BB cpio -t < rd.cpio 2>/dev/null) | grep -E '^(first_stage_ramdisk/|system/etc/)?fstab\.' ); do
        ( cd $2 && $BB cpio -i -d "$_c" < rd.cpio 2>/dev/null )
        [ -s $2/$_c ] && { _fs=$_c; break; }
    done
    rm -f $2/rd.cpio
    [ -n "$_fs" ] || fail "the boot image's ramdisk has no fstab"
    echo $_fs
}
vendor_fstab_patch() {   # vendor device (mapped rw), fstab file name, data, meta: in place; erofs stores it flat inline
    _v=$1; _f=/etc/$(basename $2)
    case "$(fs_of $_v)" in
    erofs) ;;
    ext4)   # ext4 is written by mounting it
        _vm=/tmp/rb-vmnt; mkdir -p $_vm; run mount -t ext4 $_v $_vm || fail "cannot mount vendor"
        [ -f $_vm$_f ] || { umount $_vm; fail "vendor has no $_f"; }
        fstab_patch $_vm$_f /tmp/rb-vfstab.new "$3" "$4"; cat /tmp/rb-vfstab.new > $_vm$_f; rm /tmp/rb-vfstab.new
        umount $_vm; return ;;
    *) fail "vendor is $(fs_of $_v): not handled" ;;
    esac
    _vi=$($B/dump.erofs --path=$_f $_v 2>&1) || { echo "$_vi" >> $LOG; fail "vendor has no $_f"; }
    _vnid=$(echo "$_vi" | sed -n 's/.*NID: \([0-9]*\).*/\1/p')
    _vsz=$(echo "$_vi" | sed -n 's/^Size: \([0-9]*\).*/\1/p')
    _visz=$(echo "$_vi" | sed -n 's/^Inode size: \([0-9]*\).*/\1/p')
    _vxsz=$(echo "$_vi" | sed -n 's/.*Xattr size: \([0-9]*\).*/\1/p')
    echo "$_vi" | grep -q "Layout: 2 " && [ "$_vsz" -lt 4096 ] || fail "vendor $_f is not stored flat inline: not handled"
    _vmb=$($B/dump.erofs -s $_v | sed -n 's/^Filesystem inode metadata start block: *\([0-9]*\).*/\1/p')
    _voff=$((_vmb * 4096 + _vnid * 32 + _visz + _vxsz))
    _vw=/tmp/rb-vfstab; rm -rf $_vw; mkdir -p $_vw
    $B/dump.erofs --cat --nid=$_vnid $_v > $_vw/orig 2>>$LOG
    [ "$(stat -c %s $_vw/orig)" = "$_vsz" ] || fail "cannot read vendor $_f"
    $BB dd if=$_v bs=1 skip=$_voff count=$_vsz 2>/dev/null > $_vw/disk
    cmp -s $_vw/orig $_vw/disk || fail "vendor $_f is not where it was computed"
    fstab_patch $_vw/orig $_vw/new "$3" "$4"
    $BB dd if=$_vw/new of=$_v bs=1 seek=$_voff conv=notrunc,fsync 2>/dev/null || fail "cannot write vendor $_f"
    echo 3 > /proc/sys/vm/drop_caches
    $B/dump.erofs --cat --nid=$_vnid $_v 2>/dev/null | cmp -s - $_vw/new || fail "vendor $_f did not read back patched"
    rm -rf $_vw
}
labels_add() {   # maps file, data, meta: the item's partitions in the system's SELinux name list (file_contexts)
    # Android labels a partition by its name, and knows only the phone's own names: vold may not open a data partition
    # without the label, so /data is never encrypted and the first start ends in recovery ("init_user0_failed").
    # Every partition's list is read, so one line in any of them does it: the first that is writable (ext4) takes it.
    for _lp in system_ext:/etc/selinux/system_ext_file_contexts product:/etc/selinux/product_file_contexts \
               vendor:/etc/selinux/vendor_file_contexts system:/system/etc/selinux/plat_file_contexts; do
        _ld=$(awk -v n="i-${_lp%%:*}" '$2==n {print $3}' "$1"); _lf=${_lp#*:}
        [ -n "$_ld" ] && [ "$(fs_of $_ld)" = ext4 ] || continue
        # blocks shared between files: such an ext4 can only be read
        $B/tune2fs -l $_ld 2>/dev/null | grep -q '^Filesystem features:.*shared_blocks' && continue
        _lm=/tmp/rb-lmnt; mkdir -p $_lm
        mount -t ext4 $_ld $_lm 2>>$LOG || continue
        _lr=1
        if [ -s $_lm$_lf ]; then
            { echo; echo "/dev/block/by-name/$2 u:object_r:userdata_block_device:s0"
              [ -z "$3" ] || echo "/dev/block/by-name/$3 u:object_r:metadata_block_device:s0"; } >> $_lm$_lf 2>>$LOG &&
                sync && grep -q "^/dev/block/by-name/$2 " $_lm$_lf && _lr=0
        fi
        run umount $_lm || fail "cannot unmount ${_lp%%:*}"
        [ $_lr = 0 ] || continue
        ext4_check $_ld || fail "${_lp%%:*}: ext4 check failed after the edit"
        say "ok Android's security rules know $2${3:+ and $3} (${_lp%%:*})"
        return 0
    done
    say "ok (Android's security rules do not know $2, and this zip's cannot be changed: a newer Android may not start)"
}
item_boot_build() {   # in out super data meta: the zip's boot image, for the item: its command line names the super
    # partition; its ramdisk gets the patched fstab as a second cpio archive (the kernel unpacks both, the later
    # file wins), so the original ramdisk stays byte for byte
    _bi=$1; _bo=$2; _bw=/tmp/rb-ibuild; rm -rf $_bw; mkdir -p $_bw/x
    _bs0=$(img_start $_bi); img_head $_bi $_bs0
    case "$_bs0:$I_hv" in 0:[12]|$IMG_BEHIND:*) img_plain $_bi $_bw/plain || fail "its boot image is not one RobustBoot can read"; _bi=$_bw/plain ;; esac
    _bks=$(u32 $_bi 8); _brs=$(u32 $_bi 16); _bss=$(u32 $_bi 24); _bps=$(u32 $_bi 36)
    [ "$_bss" = 0 ] || fail "the boot image has a second stage: not handled"
    _bkp=$(( (_bks + _bps - 1) / _bps ))
    _bf=$(ramdisk_fstab $_bi $_bw/x) || exit 1
    fstab_patch $_bw/x/$_bf $_bw/fstab "$4" "$5"
    mv $_bw/fstab $_bw/x/$_bf; chmod 640 $_bw/x/$_bf
    $BB dd if=$_bi bs=$_bps skip=$((1 + _bkp)) count=$(( (_brs + _bps - 1) / _bps )) 2>/dev/null | $BB dd bs=1048576 count=$_brs iflag=count_bytes,fullblock 2>/dev/null > $_bw/rd
    # the overlay in the original's compression (the kernel takes mixed ones too, but keep it plain)
    ( cd $_bw/x && echo $_bf | $BB cpio -o -H newc 2>/dev/null | $BB gzip -9 > ../over.gz )
    _bpad=$(( (4 - _brs % 4) % 4 + $(rd_gap $_bw/rd) ))
    { cat $_bw/rd; $BB head -c $_bpad /dev/zero; cat $_bw/over.gz; } > $_bw/rd2
    _bnrs=$(stat -c %s $_bw/rd2)
    { $BB head -c $((_bps + _bkp * _bps)) $_bi; cat $_bw/rd2; $BB head -c $(( (_bps - _bnrs % _bps) % _bps )) /dev/zero; } > $_bo
    put32 $_bo 16 $_bnrs
    [ "$(u32 $_bo 16)" = $_bnrs ] || fail "cannot set the ramdisk size"
    img_set_cmdline $_bo "$(img_cmdline $_bi)"
    img_set_opt $_bo androidboot.super_partition $3
    $BB dd if=$_bo bs=$_bps skip=$((1 + _bkp)) count=$(( (_bnrs + _bps - 1) / _bps )) 2>/dev/null | $BB dd bs=1048576 count=$_brs iflag=count_bytes,fullblock 2>/dev/null | cmp -s - $_bw/rd ||
        fail "the item's ramdisk does not start with the original"
    [ $_bs0 = 0 ] || { { $BB dd if=$1 bs=$IMG_BEHIND count=1 2>/dev/null; cat $_bo; } > $_bw/both && mv $_bw/both $_bo; }   # its second bootloader
    rm -rf $_bw
}
dm_release() {   # unmount and remove every device-mapper device (TWRP's map of the super partition, a failed run's)
    for n in $($RBLP dm-list | awk '{print $1}'); do
        d=$(readlink -f /dev/block/mapper/$n 2>/dev/null)
        # an unlocked /data (rbdata...) has no link there: found by its number
        [ -n "$d" ] && [ -e "$d" ] || d=/dev/block/dm-$($RBLP dm-list | awk -v n="$n" '$1==n {sub(/.*:/, "", $2); print $2}')
        for m in $(mounts_of "$d"); do
            run umount $m || run umount -l $m
        done
        run $RBLP dm-remove $n || fail "cannot remove the mapping $n (in use?)"
    done
}
boot_too() {   # plan item: bootpart=1 (the system the boot partition starts was replaced): its new boot image there too
    grep -qx 'bootpart=1' "$1" || return 0
    b=$(dev_of boot) || fail "no boot partition"; guard $b
    is_rb_boot $b && { say "ok RobustBoot is in boot: the menu starts it"; return 0; }
    say "step Writing its boot image to the boot partition"
    write_verify $ITEMS/$2/boot.img $b
    say "ok boot holds it now (read back and compared)"
}
op_install_item() {
    plan=$1
    [ -r "$plan" ] || fail "no plan $plan"
    z=$(plan_get zip $plan); id=$(plan_get item $plan); nm=$(plan_get name $plan)
    sp=$(plan_role $plan sys); dp=$(plan_role $plan data); mp=$(plan_role $plan meta)
    zn="$(basename "$z")"; [ -z "$SIDE" ] || zn="the zip from the computer"
    say "title Install $zn as ${nm:-$id}"
    echo "$id" | grep -qE '^[a-z0-9][a-z0-9-]{0,39}$' || fail "bad item id: $id"
    [ -r "$z" ] || fail "cannot read $z"
    [ -n "$sp" ] && [ -n "$dp" ] && [ -n "$mp" ] || fail "the plan needs partitions for sys, data and meta"
    [ -d $ITEMS/$id ] && [ "$RB_REPLACE" != 1 ] && fail "a boot item $id exists already"

    say "step Reading the zip"
    device_check "$z"
    w=/tmp/rb-item; rm -rf $w; mkdir -p $w
    for f in META-INF/com/google/android/update-binary unsparse_super_empty.img dynamic_partitions_op_list boot.img; do
        /system/bin/unzip -p "$z" $f > $w/$(basename $f) 2>>$LOG
        [ -s $w/$(basename $f) ] || fail "the zip has no $f (an Android zip with dynamic partitions is needed)"
    done
    chmod 755 $w/update-binary
    $RBLP dump $w/unsparse_super_empty.img > $w/layout || fail "the zip's super layout does not read"
    s0=$(awk '$1=="bdev" {print $3; exit}' $w/layout); s1=$(awk '$1=="bdev" {n++} $1=="bdev" && n==2 {print $3}' $w/layout)
    b1=$(awk '$1=="bdev" {n++} $1=="bdev" && n==2 {print $2}' $w/layout)
    say "ok layout: $(awk '$1=="bdev" {printf "%s %d MiB  ", $2, $3/1048576}' $w/layout)"
    mkdir -p $w/rd; fsn=$(ramdisk_fstab $w/boot.img $w/rd) || exit 1
    od_=$(fstab_dev $w/rd/$fsn /data); om_=$(fstab_dev $w/rd/$fsn /metadata)
    [ -n "$od_" ] || fail "its fstab mounts no by-name partition at /data"
    [ ${#dp} -le ${#od_} ] || fail "the data partition's name must be at most ${#od_} characters (it replaces $od_ in place)"
    [ -z "$om_" ] || [ ${#mp} -le ${#om_} ] || fail "the metadata partition's name must be at most ${#om_} characters (it replaces $om_)"
    say "ok its fstab: /data on $od_${om_:+, /metadata on $om_} ($fsn); the item uses $dp${om_:+ and $mp}"

    # partitions: made now, or there already from an earlier run (all of them, else the plan does not fit the disk)
    plan_parts $plan
    pre_format
    sd=$(dev_of $sp) || fail "no partition $sp"; guard $sd
    dd_=$(dev_of $dp) || fail "no partition $dp"; guard $dd_
    md_=$(dev_of $mp) || fail "no partition $mp"; guard $md_
    ssz=$(size_of $sd)
    [ $ssz -ge $((s0 + ${s1:-0})) ] || fail "$sp is $((ssz / 1048576)) MiB; the zip's layout needs $(((s0 + ${s1:-0}) / 1048576)) MiB"

    say "step Preparing $sp"
    unmount_dev $sd
    dm_release
    L0=$($RBLP window $sd 0 $s0) || fail "loop device"
    # the empty layout is written through the window: the installer checks that its block device is that size
    run $RBLP init-from $L0 $w/unsparse_super_empty.img || fail "cannot write the zip's empty layout"
    L1=""; [ -n "$s1" ] && { L1=$($RBLP window $sd $s0 $s1) || fail "loop device"; }
    : > $w/boot.out
    fake_byname
    ln -sf $L0 $f/system; [ -n "$L1" ] && ln -sf $L1 $f/$b1; ln -sf $w/boot.out $f/boot
    say "ok windows: system = $L0 ($((s0 / 1048576)) MiB)${L1:+, $b1 = $L1 ($((s1 / 1048576)) MiB at $((s0 / 1048576)) MiB)}"

    lock_others "$sp" "$dp" "$mp"
    say "step Running the zip's installer"
    say "watch $(disk_of $sd)"
    run_updater "$z" $f; r=$?
    [ $r = 0 ] && { run_extras $f || r=$?; }
    sync
    unlock_parts
    # whatever the result: the installer's mappings and the windows go, the phone's own super is mapped again
    for n in $($RBLP dm-list | awk '{print $1}'); do run $RBLP dm-remove $n; done
    losetup -d $L0; [ -n "$L1" ] && losetup -d $L1
    run $RBLP map $(dev_of system) || echo "no system of the phone's own to map again" >> $LOG
    [ $r = 0 ] || fail "the installer stopped with error $r (see the log)"
    [ -s $w/boot.out ] || fail "the installer wrote no boot image"
    say "ok installed into $sp"

    say "step Making $sp stand alone"
    run $RBLP flatten $sd $sp $s0 || fail "flatten failed"
    $RBLP dump $sd > $w/new-layout || fail "the new layout does not verify"
    grep -q "^bdev $sp " $w/new-layout && [ "$(grep -c '^bdev' $w/new-layout)" = 1 ] || fail "the new layout is not one block device"
    say "ok one block device; $(grep -c '^part' $w/new-layout) partitions"

    say "step Checking every partition"
    for n in $($RBLP dm-list | awk '{print $1}'); do case $n in i-*) run $RBLP dm-remove $n ;; esac; done
    $RBLP map $sd i- rw > $w/maps || fail "cannot map the new partitions"
    for pn in $(awk '$1=="part" {print $2}' $w/new-layout); do
        d=$(awk -v n="i-$pn" '$2==n {print $3}' $w/maps)
        t=$(fs_of $d)
        case $t in
        erofs) run $B/fsck.erofs $d || fail "$pn: erofs check failed" ;;
        ext4) ext4_check $d || fail "$pn: ext4 check failed" ;;
        *) fail "$pn: unknown filesystem '$t'" ;;
        esac
        echo "sha256 $pn $(sha256sum $d | cut -d' ' -f1)" >> $LOG
    done
    say "ok every filesystem checks clean (sha256 in the log)"

    say "step Pointing it at its own data"
    vd=$(awk '$2=="i-vendor" {print $3}' $w/maps)
    [ -n "$vd" ] || fail "no vendor partition"
    vendor_fstab_patch $vd $fsn $dp $mp
    labels_add $w/maps $dp "${om_:+$mp}"
    for n in $(awk '{print $2}' $w/maps); do run $RBLP dm-remove $n; done
    # the item is made aside and moved into place last: a failed run leaves no half item in the boot menu
    ni=$w/new-item; mkdir -p $ni
    item_boot_build $w/boot.out $ni/boot.img $sp $dp $mp
    h=$(sha256sum $ni/boot.img | cut -d' ' -f1)
    # what it uses: its own partitions, and the phone's that its fstab mounts (shared with the other systems)
    uses="$sp:sys${om_:+,$mp:meta},$dp:data"
    for x in $(awk '$1 !~ /^#/ && $1 ~ /by-name\// {print $1 "|" $2}' $w/rd/$fsn | sort -u); do
        pn=$(echo "${x%%|*}" | sed 's#.*/by-name/##'); mt=${x#*|}
        case $mt in /data|/metadata|/boot|/recovery|/misc) continue ;; /cache) r=cache ;; *) r=fw ;; esac
        case ",$uses," in *",$pn:"*) ;; *) uses="$uses,$pn:$r" ;; esac
    done
    cat > $ni/item <<EOF
name=${nm:-$id}
kind=android
kernel=$(kver_of $ni/boot.img)
where=Internal eMMC (its own partitions)
uses=$uses
sha256=$h
EOF
    store_item $id $ni $h; item_rom_set $id "$(plan_get zip $plan)"
    say "ok /data -> $dp${om_:+, /metadata -> $mp}; super -> $sp"
    boot_too $plan $id
    rm -rf $w
    install_finish "${nm:-$id} is installed and in the boot menu"
}
