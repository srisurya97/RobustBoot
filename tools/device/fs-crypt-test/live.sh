# live.sh <first|next|last> <seed> <clean|cut> [rounds]: as real.sh, on the encrypted /data of an installed Android in use, read-write
# whatever rb.unlock says, with the keys of this start's unlock. ONLY with a backup of userdata and /metadata's partition: start that
# Android between the turns. Pushed to /tmp/wt with rb-fstest; run in one shell of its own (setsid).
W=/tmp/wt; T=$W/rb-fstest; U=/rb/unlock; B=/rb/bin; K=/tmp/.rb-keys/userdata; L=/cache/wt; D=/dev/block/by-name/userdata; st=0; R=${4:-3}
export PATH=/system/bin:/rb/bin
say() { echo "[$(cut -d' ' -f1 /proc/uptime)] $*"; }
bad() { say "PROBLEM: $*"; st=1; }
drop() { sync; echo 3 > /proc/sys/vm/drop_caches; }
[ -s $K/md ] || { echo "no kept keys: not run"; exit 1; }
mkdir -p $L; chmod 755 $T; $B/busybox cat /dev/kmsg > $W/kmsg.all & KP=$!; T0=$(cut -d. -f1 /proc/uptime)000000
down() { n=0; while grep -q ' /data ' /proc/mounts; do umount /data 2>/dev/null || sleep 1; n=$((n + 1)); [ $n -gt 15 ] && return 1; done; $U/rb-dmkey unmap rbdata 2>/dev/null; return 0; }
map() { $B/busybox blockdev --setrw $D; N=$($U/rb-dmkey map rbdata $D $K/md) && sleep 1; }
up() { read -r t o < $K/mnt; mount -t $t -o "$o" $N /data; }
keys() { for f in $K/fs-*; do $U/rb-fskey add /data $f >/dev/null || return 1; done; }
fsck() { $B/fsck.f2fs -f --dry-run $N > $W/fsck.txt 2>&1; say "fsck: $? $(grep -c '\[Fail\]' $W/fsck.txt) failures"; grep '\[Fail\]' $W/fsck.txt; [ "$(grep -c '\[Fail\]' $W/fsck.txt)" = 0 ] || bad fsck; }
end() { kill $KP; grep -v audit $W/kmsg.all | awk -F, -v s=$T0 '$3+0 > s || /^ /' > $W/kmsg; p=$(grep -ciE 'cut here|WARNING|BUG:|Oops|I/O error|Call trace|f2fs.*(corrupt|inconsist|error)' $W/kmsg); say "kernel log: $p problems"; [ $p = 0 ] || { grep -iE 'cut here|WARNING|BUG:|Oops|I/O error|f2fs' $W/kmsg | head; st=1; }; sync; say "end, status $st"; exit $st; }
say "kernel $(uname -r), turn $1 $2 $3"
down || { bad "/data is in use"; end; }
map || { bad map; end; }
[ $1 = first ] || [ -e $L/cut ] || fsck    # after a cut its journal is still to be replayed
rm -f $L/cut
up || { bad mount; end; }
if [ $1 != first ]; then say "locked: gc $($T gc /data 60)"; fi
keys || bad key
E=/data/media/0/wt; P=/data/wt
[ $1 = first ] && { rm -rf $E $P; mkdir $E $P; find /data/media/0 /data/system /data/app -type f ! -path '*/wt/*' 2>/dev/null | head -400 | tr '\n' '\0' | xargs -0 sha256sum > $L/a.sum 2>/dev/null; }
say "encrypted folder: $($U/rb-fskey policy $E 2>/dev/null | cut -c1-6)..., plain folder: $($U/rb-fskey policy $P 2>&1 | grep -c .) line"
drop
if [ $1 != first ]; then for d in enc plain; do [ $d = enc ] && F=$E || F=$P; o=$($T check $F $L/$d.list) && say "from the other kernel, $d: $o" || { say "$o"; bad "$d from the other kernel"; }; done; fi
if [ $1 = first ]; then x=$(sha256sum -c $L/a.sum 2>/dev/null | grep -vc ": OK"); say "$(wc -l < $L/a.sum) of Android's own files looked at, changed: $x"; [ "$x" = 0 ] || bad "Android's own files"; fi
if [ $1 != last ]; then
    for r in $(seq 1 $R); do
        for d in enc plain; do [ $d = enc ] && F=$E || F=$P; o=$($T work $F $L/$d.list $2$r 900 64 1024 2>&1) || bad "$d round $r"; say "round $r $d: $o"; done
        say "round $r $($T gc /data 40)"; drop
        for d in enc plain; do [ $d = enc ] && F=$E || F=$P; $T check $F $L/$d.list > $W/o || { cat $W/o; bad "$d after moving"; }; done
    done
    # many blocks moved while the keys are not there
    down && map && up || { bad "second mount"; end; }
    say "locked: gc $($T gc /data 200)"; drop; keys || bad key
    for d in enc plain; do [ $d = enc ] && F=$E || F=$P; $T check $F $L/$d.list > $W/o && say "after moving while locked, $d: $(cat $W/o)" || { cat $W/o; bad "$d after moving while locked"; }; done
fi
if [ $3 = cut ]; then
    for d in enc plain; do [ $d = enc ] && F=$E || F=$P; say "fsync only, $d: $($T work $F $L/$d.list 9$2 80 64 1024 fsync 2>&1)"; done
    : > $L/cut; sync $L/cut 2>/dev/null; $T cut /data && say "power cut simulated"; down || bad umount
else [ $1 = first ] && { drop; x=$(sha256sum -c $L/a.sum 2>/dev/null | grep -vc ": OK"); say "Android's own files after all rounds, changed: $x"; [ "$x" = 0 ] || bad "Android's own files"; }; down || bad umount; map && fsck; $U/rb-dmkey unmap rbdata; fi
end
