# turn.sh <folder on the card> <first|next|last> <seed> <clean|cut>: one kernel's turn on the scratch image
D=$1; W=/tmp/wt; T=$W/rb-fstest; M=$W/mnt; IMG=$D/scratch.img; U=/rb/unlock; B=/rb/bin; st=0
say() { echo "[$(cut -d' ' -f1 /proc/uptime)] $*"; }
bad() { say "PROBLEM: $*"; st=1; }
drop() { sync; echo 3 > /proc/sys/vm/drop_caches; }
$B/busybox cat /dev/kmsg > $W/kmsg.all & KP=$!
T0=$(cut -d. -f1 /proc/uptime)000000; say "kernel $(uname -r)"; mkdir -p $M; chmod 755 $T
[ $2 = first ] && { dd if=/dev/zero of=$IMG bs=1M count=300 2>/dev/null || exit 1; sync; }
L=$($B/busybox losetup -f); $B/busybox losetup $L $IMG || exit 1
end() { umount $M 2>/dev/null; $U/rb-dmkey unmap rbscratch 2>/dev/null; $B/busybox losetup -d $L; sync; say "end, status $st"; exit $st; }
N=$($U/rb-dmkey map rbscratch $L $W/k.md) || { bad map; end; }; sleep 1; say "loop $L mapping $N"
O=nosuid,nodev,noatime,nodiscard,inlinecrypt,fsync_mode=nobarrier
if [ $2 = first ]; then
    $B/mkfs.f2fs -f -q -t 0 -g android -O encrypt,extra_attr,inode_checksum,sb_checksum,quota,project_quota $N || { bad mkfs; end; }
fi
mount -t f2fs -o $O $N $M || { bad mount; end; }
if [ $2 = first ]; then
    mkdir $M/enc $M/plain; id=$($U/rb-fskey add $M $W/k.fs); $T policy $M/enc $id || { bad policy; end; }
else
    say "locked: names shown encrypted: $(ls $M/enc | grep -vc '^f0')"
    say "gc without the file key: $($T gc $M 60)"
    drop; $T check $M/plain $D/plain.list || bad "plain, before the key"
    $U/rb-fskey add $M $W/k.fs >/dev/null || bad key
    drop
    for d in enc plain; do say "from the other kernel, $d: $($T check $M/$d $D/$d.list)"; $T check $M/$d $D/$d.list >/dev/null || bad "$d from the other kernel"; done
fi
[ $2 = last ] && { umount $M; $B/fsck.f2fs -f --dry-run $N > $W/fsck.txt 2>&1; say "fsck: $? $(grep -c '\[Fail\]' $W/fsck.txt) failures"; end; }
for r in 1 2 3; do
    for d in enc plain; do say "round $r $d: $($T work $M/$d $D/$d.list $3$r 700 48 1024 2>&1)"; done
    say "round $r $($T gc $M 40)"; drop
    for d in enc plain; do $T check $M/$d $D/$d.list > $W/o || { cat $W/o; bad "$d after moving"; }; done
done
if [ $2 = first ]; then for d in enc plain; do i=0; while [ $i -lt 4000 ]; do echo RBMARK-PLAINTEXT; i=$((i + 1)); done > $M/$d/marker; done; fi
for d in enc plain; do say "marker in $d: $(grep -c RBMARK $M/$d/marker) lines"; done
for d in enc plain; do say "more to move, $d: $($T work $M/$d $D/$d.list 7$3 300 48 1024 2>&1)"; done
# the riskiest case: many encrypted files' blocks moved while their key is not there
umount $M || bad umount; mount -t f2fs -o $O $N $M || { bad "second mount"; end; }
say "locked names: $(ls $M/enc | grep -vc '^f0'); $($T gc $M 200)"; sync; drop
$U/rb-fskey add $M $W/k.fs >/dev/null || bad key
for d in enc plain; do say "after moving while locked, $d: $($T check $M/$d $D/$d.list)"; $T check $M/$d $D/$d.list >/dev/null || bad "$d after moving while locked"; done
sync
if [ $4 = cut ]; then
    for d in enc plain; do say "fsync only, $d: $($T work $M/$d $D/$d.list 9$3 60 48 1024 fsync 2>&1)"; done
    $T cut $M && say "power cut simulated"; umount $M || bad umount
else
    umount $M || bad umount
    $B/fsck.f2fs -f --dry-run $N > $W/fsck.txt 2>&1; say "fsck: $? $(grep -c '\[Fail\]' $W/fsck.txt) failures"
fi
marks() { $B/busybox tr -cs 'A-Z-' '\n' < $1 | $B/busybox grep -c RBMARK-PLAINTEXT; }
drop; say "marker lines behind the metadata key (control, only the plain folder's): $(marks $N)"
$U/rb-dmkey unmap rbscratch || bad unmap
echo 3 > /proc/sys/vm/drop_caches; say "plain text in the raw image: $(marks $IMG)"
sleep 1; kill $KP; grep -v audit $W/kmsg.all | awk -F, -v s=$T0 '$3+0 > s || /^ /' > $W/kmsg; say "kernel log: $(grep -ciE 'cut here|WARNING|BUG:|Oops|I/O error|Call trace' $W/kmsg) problems"; grep -iE 'f2fs|cut here|WARNING|BUG:|Oops' $W/kmsg | tail -12; cp $W/kmsg $D/kmsg-$3.txt
$B/busybox losetup -d $L; sync; say "end, status $st"; exit $st
