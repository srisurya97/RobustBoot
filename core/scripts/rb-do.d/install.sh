# Part of rb-do.sh, which reads it: an installer zip, run as TWRP runs it.
# The phone's own logical partitions during an install, as in TWRP: mapped writable and used by nobody, so that a ROM's
# installer can remove them and make its own, and a GApps zip can mount and fill them. Afterwards they are mapped again from
# what the zip left, read-only. An unlocked /data (rbdata...) stays as it is.
# What an installer must not write, locked in the kernel while it runs: read-only for every program, whatever its scripts do
# (a LineageOS zip unmounted the stand-ins it was given and wrote the phone's own system partition, santoni 2026-12-22).
# Mounted ones are left out. unlock_parts: every partition as its class says again (also when rb-do ends).
lock_parts() {
    for n_ in "$@"; do
        d_=$(dev_of $n_) || continue
        grep -qE "^/dev/(block/)?$(basename $d_) " /proc/mounts && continue
        $BB blockdev --setro $d_ && [ "$($BB blockdev --getro $d_)" = 1 ] || fail "cannot protect $n_: nothing was installed"
    done
}
lock_others() {   # the partitions the system being installed gets: everything else that starts or belongs to a system is locked
    gets=" $* "; ot_=""
    for n_ in boot recovery $({ sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"'; cat $ITEMS/*/item 2>/dev/null | sed -n 's/^uses=//p'; } |
              tr ',' '\n' | awk -F: '$2 != "cache" && $2 != "fw" && $1 != "" && !s[$1]++ {print $1}'); do
        case "$gets" in *" $n_ "*) ;; *) ot_="$ot_ $n_" ;; esac
    done
    lock_parts $ot_
    say "ok protected:$ot_"
}
unlock_parts() { sh /system/bin/rb-part-class.sh --apply >> $LOG 2>&1; }
# Stand-ins ($w/by-name) in place of the phone's links, for every program: nothing a script can unmount
links_swap() {   # folder with the links as the installer shall see them
    : > /tmp/rb-links
    for l_ in $1/*; do
        n_=$(basename $l_); a_=$($BB readlink $BYNAME/$n_); b_=$($BB readlink $l_)
        [ "$($BB readlink -f $BYNAME/$n_)" = "$($BB readlink -f $l_)" ] && continue
        echo "$n_ ${a_:--}" >> /tmp/rb-links
        ln -sfn $b_ $BYNAME/$n_
    done
}
links_back() {
    [ -f /tmp/rb-links ] || return 0
    while read -r n_ a_; do [ "$a_" = - ] && rm -f $BYNAME/$n_ || ln -sfn $a_ $BYNAME/$n_; done < /tmp/rb-links
    rm -f /tmp/rb-links
}
super_part() { sed -n 's/^SUPER_METADATA_PART=//p' /rb/device.env | tr -d '"'; }
super_unmap() {
    # own names (su_): a caller's $n was once the partition to delete, and became the last one unmapped here
    for su_n in $($RBLP dm-list | awk '$1 !~ /^rbdata/ {print $1}'); do
        su_d=dm-$($RBLP dm-list | awk -v n="$su_n" '$1==n {sub(/.*:/, "", $2); print $2}')
        for su_m in $(mounts_of /dev/$su_d); do
            run umount "$su_m" || run umount -l "$su_m"
        done
        run $RBLP dm-remove $su_n || { sleep 1; run $RBLP dm-remove $su_n; } || say "ok note: $su_n stays mapped (in use)"
    done
}
# Unticked partitions inside super. The zip removes the whole layout and makes it anew, and writes them all: the ones to keep
# are copied aside before (where there is most room: the card, a drive, the internal storage) and put back after.
lp_keep() {   # names: the logical ones among RB_SKIP
    : > /tmp/rb-lpkeep; [ -n "$1" ] || return 0
    ln_=0; for n in $1; do ln_=$((ln_ + $(size_of /dev/block/mapper/$n))); done
    best=""; bf=0
    for m in $(awk '$1 ~ "^/dev/" && $4 ~ /^rw/ && ($2 ~ /^\/(sdcard1|usb_otg|data)$/ || $2 ~ /^\/mnt\/rb\//) {print $2}' /proc/mounts); do
        case " $RB_FORMAT" in *" userdata:"*) [ $m = /data ] && continue ;; esac   # about to be emptied
        fr=$(( $($BB df -kP $m | awk 'NR == 2 {print $4}') )); [ $fr -gt $bf ] && { bf=$fr; best=$m; }
    done
    [ $bf -gt $((ln_ / 1024 + 65536)) ] || fail "keeping $(echo $1) needs $((ln_ / 1048576)) MiB of room for a copy: an SD card or a USB drive with that much free"
    for n in $1; do
        o=$best/.rb-keep-$n.img; say "step Copying $n aside"
        copy if=/dev/block/mapper/$n of=$o bs=1048576 || { rm -f $o; fail "cannot copy $n (see the log)"; }
        [ "$(sha256sum < $o | cut -c1-64)" = "$(sha256sum < /dev/block/mapper/$n | cut -c1-64)" ] || { rm -f $o; fail "the copy of $n differs"; }
        echo "$n $o" >> /tmp/rb-lpkeep; say "ok $n, checked"
    done
}
lp_back() {   # super is mapped again: what was kept goes over what the zip wrote. A smaller partition cannot take it
    [ -s /tmp/rb-lpkeep ] || return 0
    # mapped to write: mainline does not make a read-only mapping writable afterwards (blockdev --setrw)
    super_unmap; run $RBLP map $(dev_of $(super_part)) "" rw
    while read -r n o; do
        d=$(readlink -f /dev/block/mapper/$n); s=$(stat -c %s $o)
        if [ ! -b "$d" ]; then say "ok note: there is no $n now; the old one stays in $o"; continue; fi
        if [ "$(size_of $d)" -lt $s ]; then say "ok note: the new $n is smaller than the old one: the zip's stays"
        else
            say "step Putting the old $n back"; $BB blockdev --setrw $d 2>/dev/null
            write_verify $o $d; say "ok $n is the one from before"
        fi
        rm -f $o
    done < /tmp/rb-lpkeep
    rm -f /tmp/rb-lpkeep
    super_unmap; run $RBLP map $(dev_of $(super_part)) || say "ok note: the system partitions could not be mapped again"
}
super_open() {
    sm=$(super_part); [ -n "$sm" ] && sd_=$(dev_of $sm) || return 0
    say "step Letting go of the system partitions"
    super_unmap; : > /tmp/rb-super-open
    run $RBLP map $sd_ "" rw || say "ok note: $sm holds no layout yet: the zip has to make it"
    say "ok they are free for the installer"
}
super_back() {
    [ -f /tmp/rb-super-open ] || return 0
    rm -f /tmp/rb-super-open; super_unmap; run $RBLP map $(dev_of $(super_part)) || say "ok note: the system partitions could not be mapped again"
}
boot_back() {   # RobustBoot in boot again after an installer had the system's image there (also when rb-do ends early)
    [ -f /tmp/rb-lent ] && [ -s /tmp/rb-keep-boot.img ] || return 0
    rm -f /tmp/rb-lent; b=$(dev_of boot)
    say "step Putting RobustBoot back in boot"
    write_verify /tmp/rb-keep-boot.img $b
    say "ok RobustBoot is in boot again, read back and compared"
    rm -f /tmp/rb-keep-boot.img
}
side_end() {   # exit code: the operation that read the computer's zip has ended (core/rb-sideload tells the computer)
    [ -z "$SIDE" ] || { echo $1 > /tmp/rb-side.end.new && mv /tmp/rb-side.end.new /tmp/rb-side.end; rm -f /tmp/rb-side.img; }
    SIDE=""
}
zx() {   # zip, file in it: to stdout. busybox first; bsdtar for zip64 (4 GB and more), which busybox cannot read
    if $BB unzip -l "$1" 2>/dev/null | grep -qF " $2" && $BB unzip -p "$1" "$2" 2>/dev/null > /tmp/rb-zx.$$ && [ -s /tmp/rb-zx.$$ ]; then cat /tmp/rb-zx.$$
    else $B/bsdtar -xOf "$1" "$2" 2>>$LOG; fi
    rm -f /tmp/rb-zx.$$
}
boot_ours() {   # an install that failed after its zip wrote boot, with no item yet to give that image to: RobustBoot back
    [ ! -f /tmp/rb-lent ] && [ -s /tmp/rb-keep-boot.img ] && ! is_rb_boot $(dev_of boot) || return 0
    say "step Putting RobustBoot back in boot"; write_verify /tmp/rb-keep-boot.img $(dev_of boot); say "ok read back and compared"
}
item_id_of() {   # a name -> its id: lower case, other characters one -, 20 at most (rb-ui: install_phone_go)
    echo "$1" | tr 'A-Z' 'a-z' | sed 's/[^a-z0-9]\{1,\}/-/g; s/^-//' | cut -c1-20 | sed 's/-$//'
}
item_target() {
    if [ -n "$RB_ITEM_ID" ]; then echo "$RB_ITEM_ID"
    elif [ -n "$RB_ITEM_NAME" ]; then item_id_of "$RB_ITEM_NAME"
    else get_setting boot_default; fi
}
# What RobustBoot runs on, for an installer's umount: LineageOS's backuptool.sh, on a phone whose super is empty, looks for
# "the mounts of <nothing>" and unmounts every one: /proc, /config (USB), /cache... (santoni, 2026-12-23). Found first on
# the installer's PATH; asked for one of these, it says no; anything else goes to the real one.
KEPT_MOUNTS="/ /proc /sys /dev /tmp /config /cache"
# Which ROM an item holds, from its zip's own metadata: the product's name (lineage_<device>, infinity_<device>...) and
# the Android level. Install tells an update from another ROM, or an older Android, by them.
android_name() {   # mounted system, name so far: "LineageOS 14.1" or "Android 7.1.2" from its build.prop
    _bp=$1/system/build.prop; [ -f $_bp ] || _bp=$1/build.prop
    _av=$(sed -n 's/^ro\.lineage\.build\.version=\([0-9.]*\).*/\1/p' $_bp | head -1)
    [ -n "$_av" ] && { echo "LineageOS $_av"; return; }
    if grep -q "^ro.build.flavor=lineage_" $_bp; then   # LineageOS 14.1 still had the older property
        _av=$(sed -n 's/^ro\.cm\.version=\([0-9.]*\).*/\1/p' $_bp | head -1)
        [ -n "$_av" ] && { echo "LineageOS $_av"; return; }
    fi
    case $2 in "Android "[0-9]*) echo "$2"; return ;; esac   # from its API level: 12.1, where the system only says 12
    _av=$(sed -n 's/^ro\.build\.version\.release=\([0-9.]*\).*/\1/p' $_bp | head -1)
    [ -n "$_av" ] && echo "Android $_av" || echo "$2"
}
item_rom_set() {   # id zip
    _if=$ITEMS/$1/item; [ -f "$_if" ] || return 0
    zx "$2" META-INF/com/android/metadata 2>/dev/null | tr -d '\r' > /tmp/rb-zm.$$
    _rm=$(sed -n 's#^post-build=[^/]*/\([^/]*\)/.*#\1#p' /tmp/rb-zm.$$ | head -1); _sd=$(sed -n 's/^post-sdk-level=\([0-9]*\).*/\1/p' /tmp/rb-zm.$$ | head -1)
    grep -q "^post-build=[^/]*/\([^/]*\)/\1:" /tmp/rb-zm.$$ && _rm=""   # the phone maker's own words, copied by many ROMs: they name no ROM
    rm -f /tmp/rb-zm.$$
    { grep -vE '^(rom|sdk)=' "$_if" | if [ -n "$RB_ITEM_ID" ] && [ -n "$RB_ITEM_NAME" ]; then sed "s/^name=.*/name=$(echo "$RB_ITEM_NAME" | tr -cd 'A-Za-z0-9 ._-' | cut -c1-40)/"; else cat; fi
      [ -n "$_rm" ] && echo "rom=$_rm"; [ -n "$_sd" ] && echo "sdk=$_sd"; true; } > "$_if.new" && mv "$_if.new" "$_if" && sync
}
umount_guard() {   # folder: a umount in it
    mkdir -p $1
    { echo "#!$BB sh"
      echo "KEEP=\"$KEPT_MOUNTS\"; BB=$BB; ZIP=\"$(df_mount "$z")\""
      cat <<'GUARD'
o=""; p=""; no=0; skip=""
kept() {
    for k in $KEEP $ZIP; do [ "$1" = "$k" ] && return 0; done
    case $1 in /proc/*|/sys/*|/dev/*|/config/*|/rb/*) return 0 ;; esac; return 1
}
for a in "$@"; do
    [ -n "$skip" ] && { o="$o $a"; skip=""; continue; }
    case $a in
    -a) p="$p $($BB awk '{print $2}' /proc/mounts)" ;;
    -t|-O) o="$o $a"; skip=1 ;;
    -*) o="$o $a" ;;
    "") no=1 ;;
    *) p="$p $a" ;;
    esac
done
q=""
for a in $p; do
    m=$a; [ -b "$a" ] && { m=$($BB awk -v d="$($BB readlink -f "$a")" '$1 == d {print $2; exit}' /proc/mounts); m=${m:-$a}; }
    [ "$m" = /data ] && ! kept /data && $BB umount /sdcard 2>/dev/null   # /data's file system once more: it would stay in use
    if kept "$($BB readlink -f "$m" || echo "$m")"; then no=1; echo "umount: $a stays (RobustBoot runs on it)" >&2; else q="$q $a"; fi
done
[ -n "$q" ] || exit $no
$BB umount $o $q || no=1
exit $no
GUARD
    } > $1/umount; chmod 755 $1/umount
    # The other commands here as well: a ROM's script (backuptool.sh, for GApps' addon.d) mounts its /system over ours, and
    # the ones in /system/bin are gone while it runs
    for _a in $($BB --list); do [ -e $1/$_a ] || ln -s $BB $1/$_a; done
}
df_mount() { $BB df -P "$1" 2>/dev/null | awk 'NR == 2 {print $6}'; }   # the storage a file is on
mounts_keep() { cat /proc/mounts > $w/mounts.before; }
mounts_restore() {   # an installer with its own umount took some away all the same: back, before anything else is read
    [ -r /proc/mounts ] || $BB mount -t proc proc /proc
    while read -r d_ m_ t_ _; do
        case $m_ in /proc|/sys|/config|/dev/pts|/sys/fs/pstore|/cache|"$(df_mount0 "$z")") ;; *) continue ;; esac
        awk -v m="$m_" '$2 == m {f = 1} END {exit !f}' /proc/mounts && continue
        $BB mount -t $t_ $d_ $m_ && say "ok $m_ was unmounted by the installer: mounted again"
    done < $w/mounts.before
}
df_mount0() { awk -v f="$1" 'index(f, $2 "/") == 1 && length($2) > l {l = length($2); m = $2} END {print m}' $w/mounts.before; }
# An installer reads a piece, unpacks it, writes it, reads the next: the card waits while the eMMC works and the other way
# round. So the zip is read into free memory ahead of it (the page cache: given up by itself when memory is needed).
zip_ahead() {
    ahead=""; [ -z "$SIDE" ] || return 0   # sideload: the zip comes from the computer piece by piece
    [ $(( $(stat -c %s "$1") / 1024 + 600000 )) -lt $(awk '/^MemAvailable/ {print $2}' /proc/meminfo) ] || return 0
    # its end first: on FAT that reads the file's whole chain. The installer starts there, and waited 55 s for those few
    # blocks behind the reading ahead (2026-12-24)
    tail -c 65536 "$1" > /dev/null
    $BB dd if="$1" of=/dev/null bs=1048576 2>/dev/null &
    ahead=$!
}
op_install() {   # the zip's installer, run as TWRP runs it: update-binary <api 3> <fd for its messages> <zip>
    z=$1
    if [ -n "$SIDE" ]; then say "title Install the zip from the computer"; else say "title Install $(basename "$z")"; fi
    [ -r "$z" ] || fail "cannot read $z"
    w=/tmp/rb-install; rm -rf $w; mkdir -p $w
    say "step Reading the installer"
    zx "$z" META-INF/com/google/android/update-binary > $w/update-binary
    [ -s $w/update-binary ] || ! $BB unzip -l "$z" 2>/dev/null | grep -q ' payload\.bin$' ||
        fail "this ROM is made for phones with A/B slots (payload.bin); this phone has none. Look for the A-only version of it"
    [ -s $w/update-binary ] || fail "not an installer zip (no update-binary)"
    device_check "$z"
    chmod 755 $w/update-binary
    say "ok update-binary, $(( $(stat -c %s $w/update-binary) / 1024 )) KiB"
    b=$(dev_of boot); rm -f /tmp/rb-keep-boot.img /tmp/rb-keep-recovery.img
    [ "${RB_KEEP_BOOT:-1}" = 1 ] && is_rb_boot $b && first $b $(img_bytes $b) > /tmp/rb-keep-boot.img
    # recovery holding RobustBoot (it is not in boot yet) is put back if the zip writes recovery
    r=$(dev_of recovery) && [ "${RB_KEEP_RECOVERY:-1}" = 1 ] && [ "$(img_cmdline $r)" = "$(cat /rb/own-cmdline.txt)" ] &&
        first $r $(img_bytes $r) > /tmp/rb-keep-recovery.img
    # RobustBoot is in boot. Kernel zips (AnyKernel) and Magisk patch the image they find in boot: that must be the
    # system's, not RobustBoot. So boot holds the system's own image while the installer runs (boot_back undoes it,
    # whatever happens; a power cut leaves the system starting directly, and RobustBoot in recovery).
    # Whose image that is: the item being installed over (RB_ITEM_ID), or a new system's on the phone's own partitions
    # (RB_ITEM_NAME: it has none yet, and another system's must not become it); a zip alone: the default system's
    rm -f /tmp/rb-lent; tid=$(item_target)
    id=$tid
    if [ -f /tmp/rb-keep-boot.img ] && [ -n "$id" ] && [ -s $ITEMS/$id/boot.img ]; then
        say "step Putting $(sed -n 's/^name=//p' $ITEMS/$id/item)'s boot image in place for the installer"
        echo "$id" > /tmp/rb-lent
        write_verify $ITEMS/$id/boot.img $b
        say "ok boot holds it while the installer runs"
    fi
    case " $RB_FORMAT " in *" userdata:f2fs-android "*)
        k_=$(zip_data_fs "$z"); [ "$k_" != ext4 ] || { RB_FORMAT=$(echo "$RB_FORMAT" | sed 's/userdata:f2fs-android/userdata:ext4/'); say "ok its data: ext4, as its fstab says"; } ;; esac
    pre_format
    say "step Running it"
    say "watch $(disk_of $BYNAME/boot)"
    f=""; lps=""; rest=""
    for n in $RB_SKIP; do [ -e /dev/block/mapper/$n ] && [ ! -e $BYNAME/$n -o $n = system ] && lps="$lps $n" || rest="$rest $n"; done
    lp_keep "${lps# }"; RB_SKIP=${rest# }
    if [ -n "$RB_SKIP" ]; then   # unticked partitions: the installer sees /dev/null under their names
        fake_byname
        for n in $RB_SKIP; do ln -sf /dev/null $f/$n; done
        lock_parts $RB_SKIP
        say "ok not written: $RB_SKIP"
    fi
    super_open
    # a sideload can be stopped: rb-sideload then stops handing out the zip. CANCEL stays 0: no write of ours is ever cut
    [ -z "$SIDE" ] || echo "cancel 2" >> $ST
    zip_ahead "$z"
    run_updater "$z" $f; r=$?
    [ -z "$ahead" ] || kill $ahead 2>/dev/null
    [ -z "$SIDE" ] || echo "cancel 0" >> $ST
    unlock_parts; super_back; lp_back
    [ $r = 0 ] || boot_ours
    [ $r != 0 ] && [ -n "$SIDE" ] && [ -e $CX ] && fail "Cancelled. The system may be half installed: install it again before starting it."
    [ $r = 0 ] || fail "the installer stopped with error $r (see the log)"
    run_extras "$f" || { boot_ours; fail "a queued zip stopped (see the log); the main one was installed"; }
    sync
    if [ -f /tmp/rb-lent ]; then
        id=$(cat /tmp/rb-lent); b=$(dev_of boot); nm=$(sed -n 's/^name=//p' $ITEMS/$id/item)
        [ "$($BB dd if=$b bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "the zip left no boot image in boot: $nm keeps the one it had"
        if [ "$(sha_of_dev $b $(img_bytes $b))" = "$(sha256sum $ITEMS/$id/boot.img | cut -d' ' -f1)" ]; then
            say "ok the zip did not change $nm's boot image"
        else say "step Keeping $nm's new boot image"; item_boot_set $b $id; fi
        boot_back
    elif [ -f /tmp/rb-keep-boot.img ]; then   # the zip wrote its boot image over RobustBoot: move it into the boot item
        b=$(dev_of boot)
        if ! is_rb_boot $b; then
            say "step Keeping RobustBoot in boot"
            id=$tid; d=$ITEMS/$id
            if [ -z "$id" ] || [ ! -f $d/item ]; then   # no system there yet: the phone's own partitions become one
                nm=${RB_ITEM_NAME:-Android}
                id=$(item_id_of "$nm"); id=${id:-os}
                d=$ITEMS/$id; mkdir -p $d
                { echo "name=$nm"; echo "kind=android"; echo "kernel="
                  echo "where=Internal eMMC (the phone's own partitions)"
                  echo "uses=$(sed -n 's/^OS_PARTS=//p' /rb/device.env | tr -d '"')"; echo "sha256="; } > $d/item
                set_setting boot_default $id
            fi
            mkdir -p $d && first $b $(img_bytes $b) > $d/boot.img || fail "cannot keep the new boot image"
            h=$(sha256sum $d/boot.img | cut -d' ' -f1)
            sed -i "s/^sha256=.*/sha256=$h/; s/^kernel=.*/kernel=$(kver_of $d/boot.img)/" $d/item
            write_verify /tmp/rb-keep-boot.img $b
            say "ok the zip's boot image is now $id's; RobustBoot stays in boot"
        fi
        rm -f /tmp/rb-keep-boot.img
    fi
    # (a ROM: GApps, Magisk and kernels bring no system of their own and change nothing here)
    [ -n "$id" ] && $BB unzip -l "$z" 2>/dev/null | grep -qE ' (dynamic_partitions_op_list|system\.(new\.dat|transfer\.list).*)$' && item_rom_set "$id" "$z"
    if [ -f /tmp/rb-keep-recovery.img ]; then   # the zip wrote its own recovery: RobustBoot goes back
        r=$(dev_of recovery)
        if [ "$(img_cmdline $r)" != "$(cat /rb/own-cmdline.txt)" ]; then
            say "step Keeping RobustBoot as recovery"
            write_verify /tmp/rb-keep-recovery.img $r
            say "ok the zip's recovery was replaced by RobustBoot again"
        fi
        rm -f /tmp/rb-keep-recovery.img
    fi
    install_finish "installed"
}
data_kind() {   # fstab: what to format /data as: the first kind it lists, as Android's own first start would
    case $(awk '$1 !~ /^#/ && $2 == "/data" {print $3; exit}' "$1") in ext4) echo ext4 ;; f2fs) echo f2fs-android ;; esac
}
zip_data_fs() {   # an Android zip without a super partition: the same, from its boot image; nothing when it does not say
    $BB unzip -l "$1" 2>/dev/null | grep -q ' system\.transfer\.list$' || return 0
    _zk=/tmp/rb-zkind; rm -rf $_zk; mkdir -p $_zk/x
    $BB unzip -p "$1" boot.img > $_zk/boot 2>/dev/null
    ( ST=/dev/null; [ -s $_zk/boot ] && img_plain $_zk/boot $_zk/plain && _zl=$(ramdisk_fstab $_zk/plain $_zk/x) && data_kind $_zk/x/$_zl ) 2>>$LOG
    rm -rf $_zk
}
pre_format() {   # RB_FORMAT: name:fs ..., like TWRP's wipe before an install (chosen on the install screen)
    for spec in $RB_FORMAT; do
        fd=$(dev_of ${spec%%:*}) || fail "no partition ${spec%%:*}"; guard $fd
        say "step Formatting ${spec%%:*} (${spec#*:})"; unmount_dev $fd; fs_format $fd ${spec#*:}
        [ "${spec%%:*}" = userdata ] && remove_meta_key
        say "ok"
    done
}
install_finish() {   # message: the install screen's options afterwards (RB_WIPE_CACHE, RB_REBOOT), then done
    [ "$RB_WIPE_CACHE" = 1 ] && { say "step Wiping caches"; wipe_cache_keep; rm -rf /data/dalvik-cache 2>/dev/null; say "ok /cache and the ART cache"; }
    if [ "$RB_REBOOT" = 1 ]; then say "done $1: restarting in 3 s"; sync; side_end 0; sleep 3; setprop sys.powerctl reboot,; exit 0; fi
    say "done $1"
}

# The installer's messages (fd 3): ui_print lines become steps, progress / set_progress become "progress <percent>"
# A line without a word in it (letters drawn with | and _) goes to the log only.
# (edify: progress <part of the bar> <seconds> starts a new part; set_progress <0..1> is how far into that part)
fake_byname() {   # $w/by-name: the phone's partition links, for the installer to see changed ones
    f=$w/by-name; mkdir -p $f
    for l in $BYNAME/*; do ln -s "$(readlink -f $l)" $f/$(basename $l); done
}
# After rb-writeback: everything really onto the storage, and nothing went wrong on the way (the installer was told "done"
# before it was). The kernel's log is asked too: a device closed in between has forgotten its error.
io_errors() { dmesg 2>/dev/null | grep -cE 'I/O error|EXT4-fs error|mmc[0-9]+: .*(error|timeout)'; }
flush_checked() {   # errors before
    say "step Writing the rest to the storage"
    sync; _fe=0
    for _d in /dev/block/mapper/* $(readlink -f $BYNAME/* | sort -u); do
        [ -b "$_d" ] && [ "$($BB blockdev --getro "$_d" 2>/dev/null)" = 0 ] || continue
        $BB dd if=/dev/null of="$_d" bs=512 conv=notrunc,fsync 2>/dev/null || { echo "flush: error on $_d" >> $LOG; _fe=1; }
    done
    [ "$(io_errors)" -gt "$1" ] && { dmesg | grep -E 'I/O error|EXT4-fs error|mmc[0-9]+: .*(error|timeout)' | tail -5 >> $LOG; _fe=1; }
    [ $_fe = 0 ] && say "ok all of it is written" || say "ok note: the storage reported an error (see the log)"
    return $_fe
}
# A zip's script may allow certain phones only. One made for a whole family names the family ("mi89x7"), not this phone:
# whoever installs it decides (RB_AS_DEVICE=1, the install screen's switch); the installer then finds that name.
device_check() {   # zip: stops here, before anything is written, not halfway in the zip's own installer
    AS_DEV=$(zip_other_device "$1" | head -1)
    [ -n "$AS_DEV" ] || return 0
    [ "$RB_AS_DEVICE" = 1 ] || fail "this zip is made for $(zip_other_device "$1" | tr '\n' ' ')and this phone is $(getprop ro.product.device). If its maker says it is for this phone too, turn on \"install it anyway\". Nothing was changed"
    say "ok made for $AS_DEV, installed on $(getprop ro.product.device) as you chose"
}
props_as() {   # the phone's name for the installer, and back
    [ -n "$AS_DEV" ] || return 0
    [ -n "$OWN_DEV" ] || { OWN_DEV=$(getprop ro.product.device); OWN_BLD=$(getprop ro.build.product); }
    if [ "$1" = zip ]; then setprop ro.product.device $AS_DEV; setprop ro.build.product $AS_DEV
    else setprop ro.product.device "$OWN_DEV"; setprop ro.build.product "$OWN_BLD"; AS_DEV=""; fi
}
run_updater() {   # zip [by-name dir]: update-binary as TWRP runs it; with a dir, in a namespace where by-name is it
    mkfifo $w/pipe; _ioe=$(io_errors)
    umount_guard $w/bin; mounts_keep
    updater_reader $w/pipe &
    reader=$!
    props_as zip
    if [ -n "$2" ]; then
        for bd in /dev/block/bootdevice/by-name /dev/block/platform/*/by-name /dev/block/platform/*/*/by-name; do
            [ -d "$bd" ] && [ "$(readlink -f $bd)" != "$(readlink -f $BYNAME)" ] && fail "$bd is a folder of its own: the installer would see the real partitions"
        done
        links_swap $2; binds=true
        # Installers built before Android 8 read properties through /property_contexts (prefix and area, two fields):
        # made from this system's contexts, shown only inside the installer's namespace
        pc=""
        if [ ! -e /property_contexts ]; then
            cat /*property_contexts /system/etc/selinux/*property_contexts /vendor/etc/selinux/*property_contexts 2>/dev/null |
                awk '$1 !~ /^#/ && NF >= 2 {print $1, $2}' > $w/property_contexts
            [ -s $w/property_contexts ] && : > /property_contexts && pc=1 &&
                binds="$binds && $BB mount --bind $w/property_contexts /property_contexts"
        fi
        # Older installers (Android 7) crash reading /proc/mounts once it lists 32 mounts or more (santoni, base
        # LineageOS 14.1: SIGSEGV at unmount("/system")); TWRP has far fewer. In the installer's own namespace only,
        # what it never needs is detached: cgroups, apex, linkerconfig, pstore, binder, firmware, two /mnt tmpfs,
        # and /data (the phone's userdata: a zip that finds /data mounted would use it instead of its own).
        trim="/dev/blkio /dev/cg2_bpf /dev/cpuctl /acct /dev/cpuset /dev/memcg /dev/stune /apex /linkerconfig"
        trim="$trim /mnt/installer /mnt/androidwritable /config /sys/fs/pstore /dev/binderfs /firmware /sdcard /data"
        # A zip on the internal storage lies in /data: the installer gets that one file, read-only, at another place
        case "$(readlink -f "$1")" in
        /data/*)
            export RB_ZIP_SRC="$1" RB_ZIP_AT="$w/zip/$(basename "$1")"
            mkdir -p $w/zip; : > "$RB_ZIP_AT"; set -- "$RB_ZIP_AT" "$2"
            binds="$binds && $BB mount --bind \"\$RB_ZIP_SRC\" \"\$RB_ZIP_AT\" && $BB mount -o remount,bind,ro \"\$RB_ZIP_AT\"" ;;
        esac
        untrim=""; for m in $trim; do untrim="$untrim $BB umount -l $m 2>/dev/null;"; done
        PATH=$w/bin:/system/bin:/rb/bin unshare -m sh -c "$BB mount --make-rprivate / && $binds && {$untrim true; } && cd $w && echo \"mounts in the installer's namespace: \$(grep -c '' /proc/mounts)\" && rb-writeback ./update-binary 3 3 '$1'" \
            3>$w/pipe >> $LOG 2>&1; _r=$?
        [ -n "$pc" ] && rm -f /property_contexts
        links_back
    else
        ( cd $w && PATH=$w/bin:$PATH rb-writeback ./update-binary 3 3 "$1" 3>$w/pipe >> $LOG 2>&1 ); _r=$?
        mounts_restore
    fi
    wait $reader
    props_as phone
    rm -f $w/pipe
    # not a whole system: those bring their images with labels in them
    [ $_r != 0 ] || $BB unzip -l "$1" 2>/dev/null | grep -qE ' (dynamic_partitions_op_list|payload\.bin|system\.(new\.dat|transfer\.list|img).*)$' || labels_new "$2"
    flush_checked $_ioe || { [ $_r = 0 ] && _r=5; }
    return $_r
}
# Android refuses a file without a security label: apps cannot even read their own APK. The kernel gives a new file its
# folder's label, and lets cp carry labels over, only while an Android's policy is loaded; here that is so by chance (one
# whose data was unlocked). So after an addition (GApps and the like) every file without one gets its folder's.
labels_new() {   # by-name dir of the installer ("" for the phone's own)
    _nw=/tmp/rb-nolabel; _nm=/tmp/rb-nlm; _nn=0; mkdir -p $_nm
    for _nd in $(ls /dev/block/mapper 2>/dev/null | grep -vE '^(by-uuid|rbdata.*)$' | sed 's#^#/dev/block/mapper/#') \
               $(for _np in system cust vendor product odm; do echo "${1:-$BYNAME}/$_np"; done); do
        _nd=$(readlink -f $_nd) && [ -b "$_nd" ] && [ "$(fs_of $_nd)" = ext4 ] || continue
        $B/tune2fs -l $_nd 2>/dev/null | grep -q '^Filesystem features:.*shared_blocks' && continue
        ! grep -q "^$_nd " /proc/mounts && mount -t ext4 -o ro,noload $_nd $_nm 2>>$LOG || continue
        ( cd $_nm && $BB find . -xdev ! -name lost+found -exec getfattr -h -n security.selinux {} + ) > $_nw.out 2> $_nw.err
        umount $_nm
        { sed -n 's/^getfattr: \(.*\): No data available$/\1/p' $_nw.err
          awk '/^# file: / {f = substr($0, 9)} /^security.selinux=.*:unlabeled:/ {print f}' $_nw.out; } | sort -u > $_nw
        [ -s $_nw ] && ! grep -qx '[.]' $_nw || continue   # nothing missing; or a file system without any labels
        mount -t ext4 -o rw $_nd $_nm 2>>$LOG || { say "ok note: $(wc -l < $_nw) new files on $(basename $_nd) have no security label"; continue; }
        while IFS= read -r _nf; do   # sorted: a folder before what is in it
            _nl=$(cd $_nm && getfattr -h -n security.selinux "$(dirname "$_nf")" 2>/dev/null | sed -n 's/^security.selinux="\([^"]*\)"$/\1/p' | sed 's/\\000$//')
            [ -n "$_nl" ] && ( cd $_nm && setfattr -h -n security.selinux -v "$_nl" "$_nf" ) 2>>$LOG && _nn=$((_nn + 1))
        done < $_nw
        sync; umount $_nm || fail "cannot unmount $_nd"
    done
    rm -f $_nw $_nw.out $_nw.err
    [ $_nn = 0 ] || say "ok $_nn new files got their folder's security label"
}
# The queue (TWRP's "Add more zips"): RB_EXTRA, zip paths separated by |, each run after the main one, in order, with
# the same partitions (by-name dir $1, empty for the phone's own). Returns the first error; the main zip's
# update-binary is put back after.
run_extras() {
    [ -n "$RB_EXTRA" ] || return 0
    cp $w/update-binary $w/update-binary.main
    echo "$RB_EXTRA" | tr '|' '\n' > $w/extras
    _e=0
    while IFS= read -r x; do
        [ -n "$x" ] || continue
        say "step Installing $(basename "$x") (queued)"
        [ -r "$x" ] || { say "fail cannot read $x"; _e=1; break; }
        zx "$x" META-INF/com/google/android/update-binary > $w/update-binary
        [ -s $w/update-binary ] || { say "fail $(basename "$x") is not an installer zip"; _e=1; break; }
        chmod 755 $w/update-binary
        run_updater "$x" $1; _e=$?
        [ $_e = 0 ] || { say "fail $(basename "$x") stopped with error $_e"; break; }
        say "ok $(basename "$x")"
    done < $w/extras
    mv $w/update-binary.main $w/update-binary
    return $_e
}
plan_parts() {   # plan: its new= partitions made (or there already from an earlier run), its use= ones formatted
    have=0 want=0
    for n in $(sed -n 's/^new=//p' $1 | awk '{print $1}'); do want=$((want + 1)); [ -e $BYNAME/$n ] && have=$((have + 1)); done
    if [ $want -gt 0 ] && { [ $have = 0 ] || grep -q '^delete=' $1; }; then UNDO=1; UNDO_ITEM=$(plan_get item $1); part_apply $1
    elif [ $have != $want ]; then fail "$have of the plan's $want partitions exist: change the plan"
    elif [ $want -gt 0 ]; then say "ok partitions $(sed -n 's/^new=//p' $1 | awk '{printf "%s ", $1}')exist already (used as they are)"; fi
    for u in $(sed -n 's/^use=//p' $1 | awk '$3 != "keep" {print $1 ":" $3}'); do
        ud=$(dev_of ${u%%:*}) || fail "no partition ${u%%:*}"; guard $ud
        say "step Formatting ${u%%:*}"; unmount_dev $ud; fs_format $ud ${u#*:}; say "ok ${u#*:}"
    done
}
# An install that stops halfway must not leave its new partitions behind: they would fill the table, and the next try makes
# others. Run when rb-do ends (trap). The files of a system it replaced went with its partitions: its entry is gone already.
undo_new() {   # exit code
    [ "$1" != 0 ] && [ "$UNDO" = 1 ] && [ -n "$MADE_NOW$GONE" ] || return 0
    UNDO=""; _us=$(grep "^step " $ST | tail -1); _ul=$(tail -1 $ST); case $_ul in "fail "*) ;; *) _ul="fail stopped" ;; esac
    if [ -n "$MADE_NOW" ]; then
        say "step Taking back the partitions made for it"
        (   for _un in $MADE_NOW; do
                _ud=$(dev_of $_un) || continue; unmount_dev $_ud
                for _uh in /sys/class/block/$(basename $_ud)/holders/dm-*; do [ -e "$_uh" ] && run $RBLP dm-remove $(cat $_uh/dm/name); done
                for _uo in $($BB losetup -a | grep -F "$_ud" | grep -E "$_ud([^0-9]|\$)" | cut -d: -f1); do run $BB losetup -d $_uo; done
            done
            part_delete $MADE_DISK "$UNDO_ITEM" $MADE_NOW ) && _ul="$_ul. The partitions made for it are taken back" || _ul="$_ul. The partitions made for it are still there:$MADE_NOW"
    fi
    if [ -n "$GONE" ]; then
        _ul="$_ul. $GONE is gone: its partitions had been given up for this zip"
        if [ "$(get_setting boot_default)" = "$UNDO_ITEM" ]; then
            _ux=""; for _uy in $ITEMS/*/item; do [ -f "$_uy" ] && { _ux=$(basename $(dirname $_uy)); break; }; done
            set_setting boot_default "$_ux"
        fi
    fi
    [ -z "$_us" ] || echo "$_us" >> $ST   # the step it stopped at, not this one
    echo "$_ul" >> $ST
}
store_item() {   # id folder sha: the new boot item into place, its boot image checked
    mkdir -p $ITEMS; rm -rf "${ITEMS:?}/${1:?}.old"; [ -d $ITEMS/$1 ] && mv $ITEMS/$1 $ITEMS/$1.old
    cp -r $2 $ITEMS/$1 && [ "$(sha256sum $ITEMS/$1/boot.img | cut -d' ' -f1)" = "$3" ] || fail "cannot write the boot item"
    rm -rf "${ITEMS:?}/${1:?}.old"
}
updater_reader() {
    $BB awk -v st=$ST -v lg=$LOG '
        function pct(p) { p = int(cur * 100); if (p > 100) p = 100; if (p != last) { print "progress " p >> st; fflush(st); last = p } }
        { print "updater: " $0 >> lg; fflush(lg)
          a = $0; sub(/^ */, "", a); sub(/^[^ ]* ?/, "", a)
          if ($1 == "ui_print" && a ~ /[[:alnum:]][[:alnum:]]|[^ -~]/) { print "ok " a >> st; fflush(st) }
          else if ($1 == "progress") { base += seg; seg = $2 + 0; cur = base; pct() }
          else if ($1 == "set_progress") { cur = base + seg * ($2 + 0); pct() } }' < "$1"
}

