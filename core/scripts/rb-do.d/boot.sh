# Part of rb-do.sh, which reads it: RobustBoot in the boot partition.
# ---- RobustBoot in the boot partition ----
ITEMS=/cache/robustboot/items
MADE=/cache/robustboot/made   # the partitions RobustBoot made, one name a line
SET=/cache/robustboot/settings.conf
u32() { $BB od -An -tu4 -j"$2" -N4 "$1" 2>/dev/null | tr -d ' \n'; }
img_bytes() {   # a header v0 boot image's real length (header + kernel + ramdisk + second, page aligned)
    ks=$(u32 $1 8); rs=$(u32 $1 16); ss=$(u32 $1 24); ps=$(u32 $1 36)
    echo $(( ps + (ks + ps - 1) / ps * ps + (rs + ps - 1) / ps * ps + (ss + ps - 1) / ps * ps ))
}
# The command line is in two header fields: cmdline (512 bytes at 64: the first 511 characters) and extra_cmdline
# (1024 bytes at 608: the rest). Both are read; but santoni's bootloader passes only the first, so RobustBoot's own
# is built short (make-recovery) and img_set_cmdline refuses anything longer than 511.
img_cmdline() { { $BB dd if=$1 bs=1 skip=64 count=512; $BB dd if=$1 bs=1 skip=608 count=1024; } 2>/dev/null | tr -d '\000'; }
img_set_cmdline() {   # file "command line": written over both fields, the rest of each zeroed
    [ ${#2} -le 511 ] || fail "command line ${#2} characters: the bootloader reads only 511"
    a=$(printf '%s' "$2" | $BB cut -c1-511); z=${2#"$a"}
    $BB dd if=/dev/zero of=$1 bs=1 seek=64 count=512 conv=notrunc 2>/dev/null
    $BB dd if=/dev/zero of=$1 bs=1 seek=608 count=1024 conv=notrunc 2>/dev/null
    printf '%s' "$a" | $BB dd of=$1 bs=1 seek=64 conv=notrunc 2>/dev/null
    [ -z "$z" ] || printf '%s' "$z" | $BB dd of=$1 bs=1 seek=608 conv=notrunc 2>/dev/null
    [ "$(img_cmdline $1)" = "$2" ] || fail "the command line did not go into the header"
}
img_set_opt() {   # file key value: key=value on the image's command line, replacing an earlier one
    _oc=$(img_cmdline $1)
    case " $_oc " in *" $2="*) _oc=$(echo "$_oc" | sed "s|$2=[^ ]*|$2=$3|") ;; *) _oc="$_oc $2=$3" ;; esac
    img_set_cmdline $1 "$_oc"
}
is_rb_boot() { img_cmdline $1 | grep -q "rb.slot=boot"; }
set_setting() {   # key value
    mkdir -p $(dirname $SET); grep -v "^$1=" $SET > $SET.new 2>/dev/null; echo "$1=$2" >> $SET.new; mv $SET.new $SET
}
get_setting() { sed -n "s/^$1=//p" $SET 2>/dev/null | tail -1; }
kver_of() { sh /system/bin/rb-model.sh --kver "$1" 2>/dev/null; }
need_cache() { grep -q " /cache " /proc/mounts || fail "/cache is not mounted: boot items are kept there"; }

# RobustBoot's own image: the recovery partition, when it holds RobustBoot (its command line is ours)
rb_self_image() {   # -> /tmp/rb-self.img, with rb.slot=boot added to its command line
    r=$(dev_of recovery) || fail "no recovery partition"
    [ "$(img_cmdline $r)" = "$(cat /rb/own-cmdline.txt)" ] || fail "the recovery partition does not hold this RobustBoot"
    n=$(img_bytes $r)
    first $r $n > /tmp/rb-self.img
    img_set_cmdline /tmp/rb-self.img "$(cat /rb/own-cmdline.txt) rb.slot=boot"
}
write_verify() {   # file device
    sz=$(stat -c %s "$1"); want=$(sha256sum "$1" | cut -d' ' -f1)
    copy if="$1" of=$2 bs=1048576 conv=fsync || fail "write failed"
    echo 3 > /proc/sys/vm/drop_caches
    [ "$(sha_of_dev $2 $sz)" = "$want" ] || fail "read back differs"
}
rb_self_to_boot() {   # $b: boot
    say "step Preparing RobustBoot's image"
    rb_self_image
    [ "$(stat -c %s /tmp/rb-self.img)" -le "$(size_of $b)" ] || fail "RobustBoot is bigger than boot: nothing written"
    say "ok from the recovery partition, marked for boot"
    say "step Writing boot"
    write_verify /tmp/rb-self.img $b
    say "ok written and read back"
}
op_rb_install_boot() {
    say "title Install RobustBoot to boot"
    need_cache
    b=$(dev_of boot) || fail "no boot partition"
    guard $b
    is_rb_boot $b && fail "RobustBoot is already in boot"
    if [ "$($BB dd if=$b bs=8 count=1 2>/dev/null | tr -d '\000')" != "ANDROID!" ]; then   # wiped, or never held a system
        id=$(get_setting boot_default); os=$(sed -n 's/^name=//p' $ITEMS/$id/item 2>/dev/null)
        say "ok boot is empty: nothing to keep${os:+ ($os is in the menu already)}"
    else
    say "step Keeping what boot holds as a boot item"
    # an item with this very image is there already (RobustBoot was uninstalled from boot before): that one is used
    id=""; bn=$(img_bytes $b); h=$(sha_of_dev $b $bn)
    for i in $ITEMS/*/item; do
        [ -f "$i" ] && [ "$(stat -c %s ${i%item}boot.img 2>/dev/null)" = "$bn" ] &&
            [ "$(sha256sum ${i%item}boot.img | cut -d' ' -f1)" = "$h" ] && { id=$(basename ${i%/item}); break; }
    done
    if [ -n "$id" ]; then
        os=$(sed -n 's/^name=//p' $ITEMS/$id/item); set_setting boot_default $id; sync
        say "ok $os is kept already (the same image, sha256 ${h%${h#????????????}})"
    else
        os=$(get_setting os_name); os=${os:-Android}
        id=$(echo "$os" | tr 'A-Z' 'a-z' | sed 's/[^a-z0-9]\{1,\}/-/g; s/^-//; s/-$//' | cut -c1-20); id=${id:-os}
        d=$ITEMS/$id; mkdir -p $d
        first $b $(img_bytes $b) > $d/boot.img || fail "cannot copy boot"
        h=$(sha256sum $d/boot.img | cut -d' ' -f1)
        [ "$(sha_of_dev $b $(stat -c %s $d/boot.img))" = "$h" ] || fail "the copy differs from boot"
        { echo "name=$os"; echo "kind=android"; echo "kernel=$(kver_of $d/boot.img)"
          echo "where=Internal eMMC (its own partitions)"; echo "uses=$(sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"')"
          echo "sha256=$h"; } > $d/item
        set_setting boot_default $id
        sync
        say "ok $os kept: $(( $(stat -c %s $d/boot.img) / 1048576 )) MiB, sha256 ${h%${h#????????????}}"
    fi
    fi
    rb_self_to_boot
    say "done RobustBoot is in boot: at power-up it ${os:+starts $os or }shows the menu"
}
hdr_id() { $BB dd if=$1 bs=4 skip=144 count=5 2>/dev/null | $BB od -An -tx1 | tr -d ' \n'; }   # see rb-model.sh
hdr_label() { l=$($BB dd if=$1 bs=16 skip=3 count=1 2>/dev/null | tr -d '\000'); echo "${l:-an older build}"; }
op_rb_update_boot() {   # boot holds an other RobustBoot than recovery: put recovery's in boot; the boot items stay
    say "title Update RobustBoot in boot"
    b=$(dev_of boot) || fail "no boot partition"; r=$(dev_of recovery) || fail "no recovery partition"
    guard $b
    is_rb_boot $b || fail "boot does not hold RobustBoot: use Install"
    [ "$(hdr_id $b)" = "$(hdr_id $r)" ] && fail "boot already holds the same RobustBoot as recovery"
    say "ok boot: $(hdr_label $b), recovery: $(hdr_label $r)"
    rb_self_to_boot
    [ "$(hdr_id $b)" = "$(hdr_id $r)" ] || fail "boot and recovery still differ"
    say "done boot holds RobustBoot $(hdr_label $b) now, the same as recovery; the boot menu is unchanged"
}
op_rb_uninstall_boot() {
    say "title Uninstall RobustBoot from boot"
    need_cache
    b=$(dev_of boot) || fail "no boot partition"
    guard $b
    is_rb_boot $b || fail "boot does not hold RobustBoot"
    id=${1:-$(get_setting boot_default)}
    [ -f $ITEMS/$id/boot.img ] || fail "no boot item $id"
    say "step Checking ${id}'s image"
    want=$(sed -n 's/^sha256=//p' $ITEMS/$id/item)
    [ -z "$want" ] || [ "$(sha256sum $ITEMS/$id/boot.img | cut -d' ' -f1)" = "$want" ] || fail "its image does not match its sha256"
    say "ok intact"
    say "step Writing boot"
    write_verify $ITEMS/$id/boot.img $b
    say "ok written and read back"
    n=$(sed -n 's/^name=//p' $ITEMS/$id/item)
    [ "$RB_DROP_ITEMS" = 1 ] && { rm -rf $ITEMS; say "ok the saved boot items were deleted"; }
    say "done boot holds $n again; it starts directly"
}

op_rb_install_recovery() {
    say "title Install RobustBoot as recovery"
    b=$(dev_of boot) || fail "no boot partition"; r=$(dev_of recovery) || fail "no recovery partition"
    guard $r
    is_rb_boot $b || fail "boot does not hold RobustBoot"
    say "step Preparing the image"
    first $b $(img_bytes $b) > /tmp/rb-rec.img
    img_set_cmdline /tmp/rb-rec.img "$(cat /rb/own-cmdline.txt)"
    [ "$(img_bytes /tmp/rb-rec.img)" -le "$(size_of $r)" ] || fail "the image is bigger than recovery"
    say "ok RobustBoot from boot, without the boot marker"
    say "step Writing recovery"
    write_verify /tmp/rb-rec.img $r
    say "ok written and read back"
    say "done RobustBoot is the recovery too (Volume Up + Power)"
}

