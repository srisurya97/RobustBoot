# Part of rb-do.sh, which reads it: unlock /data and its files.
# unlock-data: /data's metadata encryption opened with the installed Android's own Keymaster (/rb/unlock, docs/design/UNLOCK.md)
# and mounted at /data, then its files (internal storage, app data) for a user without a screen lock. With one they
# stay encrypted: /tmp/rb-data-locked says so.
other_androids() {   # Androids with a /data of their own: "<data> <system> <meta> <name>"; meta is - for one that has none (Android 9 and older)
    for it in $ITEMS/*/item; do
        [ -f "$it" ] || continue
        u=$(sed -n 's/^uses=//p' $it | tr ',' '\n')
        od=$(echo "$u" | sed -n 's/:data$//p' | head -1); os_=$(echo "$u" | sed -n 's/:sys$//p' | head -1); om=$(echo "$u" | sed -n 's/:meta$//p' | head -1)
        [ -n "$od" ] && [ "$od" != userdata ] && [ -n "$os_" ] || continue
        [ -n "$om" ] || grep -qx kind=android $it || continue
        echo "$od $os_ ${om:--} $(sed -n 's/^name=//p' $it)"
    done
}
# (Android's time service, which that starts for TrustZone, sets the clock to what this Android last knew: ours again after it)
unlock_env() { sh /rb/unlock/rb-unlock-env.sh "$@" > /tmp/rb-unlock.log 2>&1; _ur=$?; sh /system/bin/rb-clock.sh load; cat /tmp/rb-unlock.log >> $LOG; return $_ur; }
unlock_why() { sed -n 's/^rb-unlock-env: //p' /tmp/rb-unlock.log | grep -v '^down$' | tail -1; }
mount_plain_data() {   # device
    [ "$(mnt_of $1)" = /mnt/rb/userdata ] && run umount /mnt/rb/userdata
    mkdir -p /data; run mount -t $(fs_of $1) -o nosuid,nodev,noatime $1 /data
}
unlock_ready() {   # the security chip's way in: what it needs of this kernel
    why=$(k_unlock_ready) || fail "$why"
    [ "$(k_unlock_mode)" = rw ] || { export RB_UNLOCK_RO=1; say "ok read-only on this kernel"; }
    # Keymaster has been used in this boot: rb-kexec-boot.sh then starts systems through a restart (/tmp: gone with it)
    echo "unlock-data $(date +%s)" > /tmp/rb-keymaster-used
}
open_plain() {   # partition: another Android's data that is not encrypted, mounted as it is. Not 0: it has to be unlocked
    _op=$(dev_of $1) && [ -n "$(fs_of $_op)" ] || return 1
    mkdir -p /mnt/rbos/$1; run mount -t $(fs_of $_op) -o nosuid,nodev,noatime $_op /mnt/rbos/$1 || return 1
    [ ! -e /mnt/rbos/$1/unencrypted/key ] || { run umount /mnt/rbos/$1; return 1; }   # its files are encrypted one by one
}
osdata_note() {   # data system meta name: Storage lists it (rb-model.sh)
    grep -v "^$1|" /tmp/rb-osdata > /tmp/rb-osdata.n 2>/dev/null
    echo "$1|$2|${3#-}|$4" >> /tmp/rb-osdata.n; mv /tmp/rb-osdata.n /tmp/rb-osdata
}
open_saved() {   # sets end (what userdata is now)
    # files kept from a deleted system: they open with their kept keys, unless a system uses the partition again
    for sp_ in $(sh /system/bin/rb-saved.sh list); do
        cat $ITEMS/*/item 2>/dev/null | sed -n 's/^uses=//p' | tr ',' '\n' | grep -q "^$sp_:" && continue
        say "step Opening the files kept in $sp_"
        if on_=$(sh /system/bin/rb-saved.sh open $sp_ 2>>$LOG); then
            say "ok your files from $on_ are open"
            if [ $sp_ = userdata ]; then end="/data is mounted: your files from $on_, a deleted system"; echo "$on_" > /tmp/rb-data-saved
            else grep -v "^$sp_|" /tmp/rb-osdata > /tmp/rb-osdata.n 2>/dev/null; echo "$sp_|||$on_ (deleted)" >> /tmp/rb-osdata.n; mv /tmp/rb-osdata.n /tmp/rb-osdata; fi
        else say "ok note: the files kept in $sp_ do not open: $on_"; fi
    done
}
reopen_moved() {   # partitions that moved up in the table were closed for it: kept files, and the data of systems that do not encrypt it
    open_saved      # (encrypted data needs its Keymaster: it opens at RobustBoot's next start)
    other_androids > /tmp/rb-others
    while read -r od os_ om nm <&6; do
        grep -q " /mnt/rbos/$od " /proc/mounts && continue
        grep -v "^$od|" /tmp/rb-osdata > /tmp/rb-osdata.n 2>/dev/null
        mv /tmp/rb-osdata.n /tmp/rb-osdata
        if open_plain $od; then osdata_note $od $os_ $om "$nm"; say "ok the data of $nm is open again"; fi
    done 6< /tmp/rb-others
}
op_open_saved() {   # only those: no Keymaster, so a system can still start from the menu without a restart first
    say "title Open kept files"; end=""; open_saved; say "done ${end:-files that were kept are listed in Storage}"
}
op_unlock_data() {
    say "title Unlock data"
    [ -x /rb/unlock/rb-unlock-env.sh ] || fail "this build has no unlock module"
    bad=""; end="/data is mounted already"
    open_saved
    so_=$(sys_on_data)   # its own root folder: neither mounted as /data nor anything to unlock
    [ -z "$so_" ] || end="$so_ lives in userdata: there is no internal storage"
    # a wiped /data that no Android has encrypted yet is mounted as it is
    if [ -n "$so_" ]; then :
    elif ! grep -q " /data " /proc/mounts && ud=$(dev_of userdata) && [ -n "$(fs_of $ud)" ]; then
        say "step Mounting /data: it is not encrypted"
        rm -f /tmp/rb-data-plain
        # used already (an Android has started on it): that system does not encrypt at all. Else it is new
        if mount_plain_data $ud; then
            if [ -e /data/system/packages.xml ]; then end="/data is mounted: the installed system does not encrypt it"; : > /tmp/rb-data-plain
            else end="/data is mounted (new and not encrypted yet)"; fi
        else bad="the new /data does not mount (see the log)"; fi
    elif ! dev_of userdata >/dev/null 2>&1; then end="there is no userdata partition"   # every system has its own
    elif ! grep -q " /data " /proc/mounts; then
        unlock_ready
        say "step Unlocking with the installed Android's Keymaster"
        if unlock_env mount && grep -q " /data " /proc/mounts; then
            sh /system/bin/rb-saved.sh list | grep -qx userdata && rm -rf /cache/robustboot/open/userdata   # the system there has its own way in
            if [ ! -s /tmp/rb-data-locked ]; then end="/data and its files are unlocked"
            elif grep -q "screen lock" /tmp/rb-data-locked; then end="/data is mounted; files behind Android's screen lock stay encrypted"
            else end="/data is mounted; its files stay encrypted: $(head -1 /tmp/rb-data-locked | cut -d' ' -f2-)"; fi
        else bad="not unlocked: $(unlock_why)"; fi
    fi
    # every other installed Android's data, with its own system's Keymaster stack and its own key: Storage lists it
    other_androids > /tmp/rb-others
    while read -r od os_ om nm <&6; do
        grep -q " /mnt/rbos/$od " /proc/mounts && continue
        [ -n "$bad" ] || say "ok $end"
        d=$(dev_of $od) || continue
        if open_plain $od; then
            say "step Opening the data of $nm ($od)"
            osdata_note $od $os_ $om "$nm"
            rm -f /tmp/rb-data-locked.$od; end="$nm: its data is open (it does not encrypt it)"; continue
        fi
        [ "$om" != - ] || { end="$nm: its data is not open (encrypted the way of older Androids, or damaged)"; continue; }
        unlock_ready
        say "step Unlocking the data of $nm ($od)"
        if RB_OS_SYS=$os_ RB_OS_META=$om RB_OS_DATA=$od unlock_env mount && grep -q " /mnt/rbos/$od " /proc/mounts; then
            osdata_note $od $os_ $om "$nm"
            if [ -s /tmp/rb-data-locked.$od ]; then end="$nm: mounted; $(head -1 /tmp/rb-data-locked.$od | cut -d' ' -f2-)"; else end="$nm: its data and files are unlocked"; fi
        else end="$nm: its data is not unlocked ($(unlock_why))"; fi
    done 6< /tmp/rb-others
    [ -z "$bad" ] || fail "$bad"
    say "done $end"
}
# unlock-files: the files of an Android user with a screen lock. The PIN, password or pattern is in /tmp/.rb-cred (written
# by rb-ui, never on a command line or in the log) and is deleted here first of all.
op_unlock_files() {   # [data partition of another Android]
    say "title Unlock files"
    [ -s /tmp/.rb-cred ] || fail "nothing was entered"
    set -- "${1:-userdata}"
    if [ "$1" != userdata ]; then
        l=$(grep "^$1|" /tmp/rb-osdata 2>/dev/null) || { rm -f /tmp/.rb-cred; fail "$1 is not mounted: unlock it first"; }
        export RB_OS_DATA=$1; RB_OS_SYS=$(echo "$l" | cut -d'|' -f2); RB_OS_META=$(echo "$l" | cut -d'|' -f3); export RB_OS_SYS RB_OS_META
    else grep -q " /data " /proc/mounts || { rm -f /tmp/.rb-cred; fail "/data is not mounted: unlock it first"; }; fi
    say "step Checking it with the phone's security chip"
    echo "unlock-files $(date +%s)" > /tmp/rb-keymaster-used
    exec 5< /tmp/.rb-cred; rm -f /tmp/.rb-cred
    sh /rb/unlock/rb-unlock-env.sh unlock-user 0 <&5 > /tmp/rb-unlock.log 2>&1; _ur=$?; exec 5<&-
    sh /system/bin/rb-clock.sh load
    cat /tmp/rb-unlock.log >> $LOG
    [ $_ur = 0 ] || fail "$(sed -n 's/^rb-unlock-env: //p' /tmp/rb-unlock.log | grep -v '^down$' | tail -1)"
    say "done the files are unlocked"
}

