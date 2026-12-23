# rb-slot.sh: the RobustBoot in the recovery partition, kept while that partition is the launch slot. Sourced.
# A start from the boot menu writes the system's boot image over recovery. RobustBoot in boot can put a copy of itself
# back, but recovery may hold another one (a newer build, the mainline kernel): what the user flashed there stays.
#   s_keep   before a start writes the slot: recovery's RobustBoot, when it is not boot's, saved in /cache
#   the system's start (rb-do.sh launch-image, rb1/start) puts the saved one back, else boot's
#   s_back   at power-up: puts it back if the start could not (its kernel cannot read /cache, or it never got there)
# Whatever is flashed in between, by any tool, is not touched: only the launch image and boot's own copy are replaced.
S_KEPT=/cache/robustboot/recovery.img
S_BB=/rb/bin/busybox
s_line() { { $S_BB dd if=$1 bs=1 skip=64 count=512; $S_BB dd if=$1 bs=1 skip=608 count=1024; } 2>/dev/null | tr -d '\000'; }
s_id() { $S_BB dd if=$1 bs=4 skip=144 count=5 2>/dev/null | $S_BB od -An -tx1 | tr -d ' \n'; }
s_u32() { $S_BB od -An -tu4 -j"$2" -N4 "$1" 2>/dev/null | tr -d ' \n'; }
s_bytes() {   # header v0: header, kernel, ramdisk, second, page aligned
    _p=$(s_u32 $1 36); _n=$_p; for _x in $(s_u32 $1 8) $(s_u32 $1 16) $(s_u32 $1 24); do _n=$((_n + (_x + _p - 1) / _p * _p)); done; echo $_n
}
s_ours() { [ "$($S_BB head -c 8 $1)" = "ANDROID!" ] && [ "$(s_line $1)" = "$(cat /rb/own-cmdline.txt)" ]; }
s_keep() {   # recovery, boot
    s_ours $1 || return 0                       # a launch image: what is saved (if anything) is still the one to keep
    if [ "$(s_id $1)" = "$(s_id $2)" ]; then rm -f $S_KEPT; return 0; fi
    [ -f $S_KEPT ] && [ "$(s_id $S_KEPT)" = "$(s_id $1)" ] && return 0
    [ -d /cache/robustboot ] || return 1
    _n=$(s_bytes $1); rm -f $S_KEPT $S_KEPT.new
    $S_BB head -c $_n $1 > $S_KEPT.new && sync &&
        [ "$($S_BB sha256sum < $S_KEPT.new)" = "$($S_BB head -c $_n $1 | $S_BB sha256sum)" ] &&
        mv $S_KEPT.new $S_KEPT && sync || { rm -f $S_KEPT.new; return 1; }
}
s_back() {   # recovery, boot: 0 = recovery holds what it should (says what was done), 1 = the caller puts boot's there
    [ -f $S_KEPT ] || { s_ours $1; return; }
    if s_ours $1; then
        _i=$(s_id $1)
        [ "$_i" = "$(s_id $S_KEPT)" ] && { rm -f $S_KEPT; return 0; }                    # back already
        [ "$_i" = "$(s_id $2)" ] || { rm -f $S_KEPT; echo "another RobustBoot was flashed to recovery: it stays"; return 0; }
    else
        case " $(s_line $1) " in *" rdinit=/rb1/start "*) ;; *) return 1 ;; esac
    fi
    s_ours $S_KEPT && [ "$(s_bytes $S_KEPT)" = "$($S_BB stat -c %s $S_KEPT)" ] || { rm -f $S_KEPT; echo "the saved recovery is damaged"; return 1; }
    _n=$($S_BB stat -c %s $S_KEPT)
    $S_BB dd if=$S_KEPT of=$1 bs=1048576 conv=fsync 2>/dev/null; sync; echo 3 > /proc/sys/vm/drop_caches
    [ "$($S_BB head -c $_n $1 | $S_BB sha256sum)" = "$($S_BB sha256sum < $S_KEPT)" ] || { echo "recovery reads back different"; return 1; }
    rm -f $S_KEPT; echo "recovery holds the RobustBoot that was flashed there"; return 0
}
