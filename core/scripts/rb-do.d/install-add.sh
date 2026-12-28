# Part of rb-do.sh, which reads it: an addition (Google apps, a kernel) for an Android in partitions of its own.
# Its installer looks for "system", "userdata" and "boot", as on a phone with one system. For the time it runs those names lead
# to that system's own partitions and to a copy of its boot image, and every other system is locked (lock_others).
item_parts() { sed -n 's/^uses=//p' $ITEMS/$1/item | tr ',' '\n' | awk -F: -v r="$2" '$2 == r {print $1}'; }   # id, role
op_install_add() {
    z=$1; id=$2; it=$ITEMS/$id
    zn="$(basename "$z")"; [ -z "$SIDE" ] || zn="the zip from the computer"
    echo "$id" | grep -qE '^[a-z0-9][a-z0-9-]{0,39}$' && [ -s $it/item ] && [ -s $it/boot.img ] || fail "no system $id"
    nm=$(sed -n 's/^name=//p' $it/item)
    say "title Add $zn to $nm"
    [ "$(sed -n 's/^kind=//p' $it/item)" = android ] || fail "$nm is not an Android: this zip is for Android"
    [ -r "$z" ] || fail "cannot read $z"
    say "step Reading the zip"
    device_check "$z"
    w=/tmp/rb-item; rm -rf $w; mkdir -p $w
    zx "$z" META-INF/com/google/android/update-binary > $w/update-binary
    [ -s $w/update-binary ] || fail "not an installer zip (no update-binary)"
    chmod 755 $w/update-binary
    # the phone's names, in the order of its profile, lead to the system's partitions of the same role
    fake_byname; own=""; first_=""
    for role in sys data meta; do
        item_parts $id $role > $w/own
        for pn in $(sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"' | tr ',' '\n' | awk -F: -v r=$role '$2 == r {print $1}'); do
            to=$(sed -n 1p $w/own); [ -n "$to" ] || break; sed -i 1d $w/own
            d=$(dev_of $to) || fail "no partition $to"; guard $d; [ $role != sys ] || unmount_dev $d   # its data may stay open (Storage shows it)
            ln -sfn $d $f/$pn; own="$own $to"
            [ -n "$first_" ] || first_=$to
        done
    done
    [ -n "$first_" ] || fail "$nm has no system partition of its own"
    [ "$first_" != "$(super_part)" ] || fail "$nm is in the phone's own partitions: this operation is for the others"
    cp $it/boot.img $w/boot.out; ln -sfn $w/boot.out $f/boot
    sd=$(dev_of $first_)
    super_unmap
    $RBLP map $sd "" rw > $w/maps 2>>$LOG || : > $w/maps   # its dynamic partitions; an Android without them has none
    say "ok $nm:$own"

    lock_others $own
    say "step Running the zip's installer"
    say "watch $(disk_of $sd)"
    run_updater "$z" $f; r=$?
    [ $r = 0 ] && { run_extras $f || r=$?; }
    sync; unlock_parts
    bad=""
    for d in $(awk '{print $3}' $w/maps) $([ -s $w/maps ] || for pn in $(item_parts $id sys); do dev_of $pn; done); do
        [ "$(fs_of $d)" != ext4 ] || ext4_check $d || bad="$bad $(basename $d)"
    done
    super_unmap
    [ -z "$(super_part)" ] || run $RBLP map $(dev_of $(super_part)) || echo "no system of the phone's own to map again" >> $LOG
    [ $r = 0 ] || fail "the installer stopped with error $r (see the log). $nm may be changed in part: if it does not start, install it again"
    [ -z "$bad" ] || fail "the file system has a fault afterwards ($bad): install $nm again"
    if cmp -s $w/boot.out $it/boot.img; then say "ok its boot image was not changed"
    else say "step Keeping its new boot image"; item_boot_set $w/boot.out $id; fi
    rm -rf $w
    install_finish "$zn was added to $nm"
}
