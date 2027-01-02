#!/bin/bash
# Plugins on a simulated phone: packing, signature, install, the locked room, folders, removal (docs/design/ADDONS.md).
# tools/sim/run.sh starts it; /s/addon.zip, when there, is a real one that is started too (SIM_ADDON=<zip>).
R=$(cat /v/current); W=$(mktemp -d /v/sim.XXXX); cd $W
apt-get install -y -qq erofs-utils gnupg zip unzip >/dev/null 2>&1
truncate -s 200M cache; truncate -s 200M card
mount -t devtmpfs dev /dev 2>/dev/null; L=$(losetup -f --show cache); C=$(losetup -f --show card)
umount /sys/fs/cgroup 2>/dev/null; mount -o remount,rw /sys 2>/dev/null   # RobustBoot mounts it itself, for the memory limit
mount --bind $R $R; for m in proc sys dev; do mount --rbind /$m $R/$m; done; mount --make-rprivate $R; mount -t tmpfs t $R/tmp
mkdir -p $R/system/etc; cat /etc/resolv.conf > $R/system/etc/resolv.conf   # what the Wi-Fi script does on a phone
cp $R/rb/devices/$SIM_DEVICE/device.env $R/rb/device.env; cp $R/rb/devices/$SIM_DEVICE/partitions.conf $R/rb/partitions.conf; cp $R/rb/devices/$SIM_DEVICE/prop.default $R/rb/prop.default
mkfs.ext4 -qF $L; mkfs.vfat $C >/dev/null 2>&1 || chroot $R /rb/bin/mkfs.fat $C >/dev/null
# a key of ours that this RobustBoot knows, and one it does not
export GNUPGHOME=$W/g; mkdir -m 700 g; for k in "Test key" "Other key"; do gpg --batch --pinentry-mode loopback --passphrase "" --quick-gen-key "$k" rsa3072 sign never 2>/dev/null; done
KEYS=$R/rb/keys/addons.gpg; [ -s $KEYS ] && echo "ok    RobustBoot has a key for plugins" || echo "FAIL  no key for plugins"
cp $KEYS $W/own.gpg; gpg --export "Test key" >> $KEYS 2>/dev/null
mkdir -p a/bin; aarch64-linux-gnu-gcc -static -O1 -w -o a/bin/probe /sim/probe.c || echo "FAIL  the probe does not compile"
aarch64-linux-gnu-gcc -static -O1 -o $R/tmp/oldkernel /sim/oldkernel.c || echo "FAIL  oldkernel does not compile"
pack() {   # out key [prop lines, the last of a name counts]
    rm -rf z; mkdir z; mkfs.erofs -zlz4hc z/addon.img a >/dev/null 2>&1; o=$1 k=$2; shift 2
    { printf '%s\n' addon=1 type=app id=probe name=probe version=1.0 versionCode=1 author=sim "description=looks around" arch=arm64 minRobustBoot=0.7.1 start=bin/probe rights=screen,network,downloads,background memory=100 "sha256=$(sha256sum z/addon.img | cut -d' ' -f1)"; printf '%s\n' "$@"; } | awk -F= '{v[$1] = $0; if (!($1 in n)) {n[$1] = ++c; o[c] = $1}} END {for (i = 1; i <= c; i++) print v[o[i]]}' > z/addon.prop
    [ -z "$k" ] || gpg --batch --armor --digest-algo SHA256 -u "$k" --detach-sign -o z/addon.prop.asc z/addon.prop 2>/dev/null
    [ -z "$EDIT" ] || eval "$EDIT"
    rm -f $R/tmp/$o; (cd z && zip -qr $R/tmp/$o .)
}
pack ok.zip "Test key"; pack two.zip "Test key" version=2.0 versionCode=2; pack none.zip ""; pack other.zip "Other key"
EDIT='sed -i s/^rights=.*/rights=screen,storage/ z/addon.prop' pack edited.zip "Test key"
EDIT='printf X | dd of=z/addon.img bs=1 seek=20000 conv=notrunc 2>/dev/null' pack damaged.zip "Test key"
pack right.zip "Test key" rights=screen,partitions; pack type.zip "Test key" type=driver; pack new.zip "Test key" minRobustBoot=99.0; pack id.zip "Test key" id=../../evil
pack up.zip "Test key" start=../../system/bin/sh; pack kern.zip "Test key" "needs=kernel>=99"; pack offline.zip "Test key" rights=screen; pack report.zip "Test key" id=reporter rights=screen,report; pack spy.zip "Test key" rights=screen,report,network
[ -f /s/addon.zip ] && cp /s/addon.zip $R/tmp/real.zip
cat > $R/tmp/t.sh <<'T'
export PATH=/rb/bin:/system/bin; D="sh /system/bin/rb-do.sh"; A="sh /system/bin/rb-addon.sh"
t() { n=$1; shift; rm -f /tmp/rb-op.status /tmp/rb-op.lock; if "$@" >/tmp/out 2>&1; then r=0; else r=1; fi; if [ "$WANT" = no ]; then [ $r = 1 ] && r=0 || r=1; fi; [ $r = 0 ] && echo "ok    $n: $(tail -1 /tmp/rb-op.status | cut -c1-110)" || { echo "FAIL  $n: $(tail -3 /tmp/rb-op.status | tr '\n' '|') $(tail -2 /tmp/out)"; }; }
c() { if eval "$2" >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; fi; }
SD=$(sed -n 's/^STORAGE_SD=//p' /rb/device.env | tr -d '"'); mkdir -p $SD /cache; mount -t ext4 $CACHE /cache; CV="mount -t vfat ${OLD:+-o umask=0} $CARD $SD"; $CV; mkdir -p /cache/robustboot $SD/Download $SD/else
OWN=/cache/robustboot/addons; ONSD=$SD/RobustBoot/addons
is() { $A look /tmp/$1 | grep -qx "$2"; }; no() { $A look /tmp/$1 | grep "^no=" | grep -q "$2"; }
c "look: signed, by whom" 'is ok.zip signature=signed && is ok.zip "signer=Test key"'; c "look: not signed" 'is none.zip signature=none && ! no none.zip .'; c "look: signed by somebody else" 'is other.zip signature=other && ! no other.zip .'
c "look: a changed list of rights" 'is edited.zip signature=bad && no edited.zip "does not fit"'; c "look: an unknown right" 'no right.zip "newer RobustBoot (right partitions)"'; c "look: an unknown type" 'no type.zip "newer RobustBoot (type driver)"'
c "look: for a later RobustBoot" 'no new.zip "needs RobustBoot 99.0"'; c "look: a bad id" 'no id.zip "id is not"'; c "look: a program outside of it" 'no up.zip "which program"'; c "look: for a later kernel" 'no kern.zip "Linux 99"'
c "look: another zip is not a plugin" '! $A look /tmp/t.sh; ! $A look /rb/os-types.conf'
t "add it to RobustBoot's own folder" $D addon-add /tmp/ok.zip $OWN; c "  it is there" '[ -s $OWN/probe/addon.img ] && [ ! -e $OWN/.new ]'
WANT=no t "a damaged one is refused" $D addon-add /tmp/damaged.zip $OWN; c "  the one there stays, nothing half is left" 'grep -qx version=1.0 $OWN/probe/addon.prop && [ ! -e $OWN/.new ] && [ ! -e $OWN/.old ]'
for z in edited right type new id up; do WANT=no t "refused: $z" $D addon-add /tmp/$z.zip $OWN; done; c "  nothing outside" '[ ! -e /cache/evil ] && [ ! -e /cache/robustboot/evil ] && [ ! -e /evil ]'
WANT=no t "not into any folder" $D addon-add /tmp/ok.zip /rb/keys; WANT=no t "nor out of a storage" $D addon-add /tmp/ok.zip "$SD/../rb/RobustBoot/addons"
t "a newer one over it" $D addon-add /tmp/two.zip $OWN; c "  it is the new one" 'grep -qx version=2.0 $OWN/probe/addon.prop'
t "onto the SD card (FAT), not signed" $D addon-add /tmp/none.zip $ONSD; c "  it is there" '[ -s $ONSD/probe/addon.img ]'
# running
go() {   # folder [frame size]: starts it, its lines in /tmp/lines, descriptor 9 speaks to it
    rm -f /tmp/in /tmp/lines; mkfifo /tmp/in; head -c 100000 /dev/zero > /tmp/fr; echo "$SD/Download" > /tmp/fo
    $A start $1 /tmp/fr /tmp/fo --paced < /tmp/in > /tmp/lines 2>/tmp/errs & P=$!; exec 9> /tmp/in
    w "^downloads"; }
w() { i=0; while ! grep -q "$1" /tmp/lines && [ $i -lt 80 ]; do i=$((i + 1)); sleep 0.1; done; grep -q "$1" /tmp/lines; }
off() { exec 9>&-; i=0; while kill -0 $P 2>/dev/null && [ $i -lt 50 ]; do i=$((i + 1)); sleep 0.1; done; }
busybox nc -lk -p 5555 -e true >/dev/null 2>&1 & N=$!
go $OWN/probe; c "it runs" 'w ^root'; grep -v "^good\|^bad" /tmp/lines | sed "s/^/      /"; cat /tmp/errs | sed "s/^/      /"
grep "^good\|^bad" /tmp/lines | sed "s/^good /ok      inside: /; s/^bad /FAIL    inside: /"
c "  it can save into the chosen folder, only there" 'grep -qx "downloads 1" /tmp/lines && [ -f $SD/Download/from-probe ]'
c "  it runs from memory: its folder can go" 'fuser -m /cache; umount /cache && mount -t ext4 $CACHE /cache'
kill -USR1 $P; c "  the storage is taken away" 'w ^closed'; echo see >&9; c "  it sees nothing of it" 'w "^sees 0"'; c "  and it can be unmounted" 'umount $SD && fsck.fat -n $CARD'; $CV
touch $SD/else/1 $SD/else/2 $SD/else/3; echo $SD/else > /tmp/fo; kill -USR2 $P; c "  another folder is given" 'w "^opened 1"'; echo see >&9; c "  it sees that one" 'w "^sees 3"'
if [ -e /sys/fs/cgroup/rb-addon-probe/memory.max ]; then echo eat >&9; c "  more memory than it may: ended" 'w "^eaten 9"'; else echo "--    no memory limit in this container"; fi
c "  no mount of it outside" '! grep -q "rb-addon-room" /proc/mounts'; off; c "it ends, nothing stays" '! kill -0 $P && [ ! -e /tmp/.rb-addon-probe.img ] && [ ! -d /sys/fs/cgroup/rb-addon-probe ]'
go $ONSD/probe; c "the one on the SD card runs as well" 'w ^root'; kill -TERM $P; sleep 0.5; c "  ended from outside: all of it" '! kill -0 $P && ! pidof probe'; exec 9>&-
kill $N
t "one without the network" $D addon-add /tmp/offline.zip $OWN; busybox nc -lk -p 5555 -e true >/dev/null 2>&1 & N=$!; go $OWN/probe; c "  reaches nothing, gets no folder" 'grep -qx "adb 0" /tmp/lines && grep -qx "downloads 0" /tmp/lines'; off; kill $N
c "the report and the internet together: refused" 'no spy.zip "only one of them"'
sh /system/bin/rb-report.sh; c "a report is made, with its zip" 'grep -qx done /tmp/rb-report/status && grep -q "^saved .*|SD card" /tmp/rb-report/status && ls $SD/RobustBoot-report-1.zip && ! grep -q "rb-report" /proc/mounts'; grep -E "^(fail|nosave)" /tmp/rb-report/status
c "  the hardware and a list of the drivers in it" '[ -s /tmp/rb-report/hardware/chips.txt ] && [ -s /tmp/rb-report/hardware/devices-and-drivers.txt ]'
# Android's own log as its kernel keeps it: cut in front, one of the system, one of the telephone (not shown), one of an app (left out of the report)
{ printf 'cut\0rest'; printf 'l\046\0\350\003\007\0\0\010\0\0\0\0\0\0\0\0\0\004Tag\0hello\nyou\0\0\0\0\0'; printf 'l\036\0\350\003\007\0\001\010\0\0\0\0\0\0\0\0\0\004Radio\0no\0\0'; printf 'l\034\0\020\047\011\0\0\010\0\0\0\0\0\0\0\0\0\006App\0mine\0'; } > /tmp/pm
c "Android's log from a restart is read" 'rb-show android-log < /tmp/pm > /tmp/pm.txt; [ "$(wc -l < /tmp/pm.txt)" = 3 ] && grep -qx "01-01 00:00:00.000  1000     7     8 I Tag: you" /tmp/pm.txt && ! grep -q Radio /tmp/pm.txt'
# whose log it is, and a system that stopped before it could write one
mkdir -p /tmp/fp; sed 's,/sys/fs/pstore,/tmp/fp,; s,D=/cache/robustboot/kernel-logs,D=/tmp/fk/kernel-logs,' /system/bin/rb-crashlog.sh > /tmp/fc.sh
echo "[ 1.0] robustboot: RobustBoot runs" > /tmp/fp/console-ramoops-0; sh /tmp/fc.sh >/dev/null; c "RobustBoot's own quiet run is no failed start" '[ ! -e /tmp/fk ]'
echo "[ 9.0] robustboot: starts Some OS 1" >> /tmp/fp/console-ramoops-0; sh /tmp/fc.sh >/dev/null; c "  a system that left no log: its name is kept" 'grep -q "|Some OS 1$" /tmp/fk/no-log && [ -z "$(ls /tmp/fk/kernel-logs)" ]'
echo "[ 0.0] Linux version 9.9-other x" > /tmp/fp/console-ramoops-0; sh /tmp/fc.sh >/dev/null; c "  one that did: kept as failed" '[ ! -e /tmp/fk/no-log ] && ls /tmp/fk/kernel-logs/0001-9.9-other.txt.gz >/dev/null'; rm -rf /tmp/fp /tmp/fk /tmp/fc.sh
{ printf 'xxIKCIKCFG_ST'; echo CONFIG_X=y | gzip; printf 'IKCFG_EDyy'; } > /tmp/ik; c "a kernel's configuration is read" '[ "$(rb-show config < /tmp/ik | gunzip -c)" = CONFIG_X=y ]'; rm -f /tmp/ik
mkdir -p /cache/robustboot/kernel-logs; { echo "# kernel: 9.9-other"; echo "# ended: x"; echo "===== console-ramoops-0"; echo "[    1.0] match id for cam_x module_id=7"; echo "===== pmsg-ramoops-0"; cat /tmp/pm.txt; echo '01-01 00:00:00.000  1000     7     8 D WifiScoreCard: update "Home net 5"'; echo "01-01 00:00:00.000  1000     7     8 E Tag: lost Home net 5 at 192.168.7.7"; } | gzip > /cache/robustboot/kernel-logs/0001-t.txt.gz
# tools that hang, fail or kill their part: the rest is collected all the same, and what is missing is named
mkdir -p /tmp/fault; sed "s,^export PATH=,export PATH=/tmp/fault:," /system/bin/rb-report.sh > /tmp/rep.sh; bad() { printf '#!/system/bin/sh\n%s\n' "$2" > /tmp/fault/$1; chmod 755 /tmp/fault/$1; }
rep() { rm -f $SD/RobustBoot-report-*; sh /tmp/rep.sh /tmp/rep; rm -f /tmp/fault/*; grep -qx done /tmp/rep/status; }
c "  a system's log in the report, the app's left out, the camera named" 'rep && grep -q "Tag: hello" /tmp/rep/kept-logs/0001-t.txt && ! grep -qE "App: mine|Home net|WifiS" /tmp/rep/kept-logs/0001-t.txt && ! grep -rqE "Home net|192.168.7.7" /tmp/rep && grep -qx "cameras=cam_x" /tmp/rep/facts.txt'; rm -f /cache/robustboot/kernel-logs/0001-t.txt.gz
bad dmesg "sleep 1000"; bad sgdisk 'kill -9 $PPID'; c "a report with a tool that hangs and one that dies: finished" 'rep && grep -q "^saved" /tmp/rep/status'; c "  the parts left out are named" 'grep -q "^skip .*|it ended early" /tmp/rep/status && grep -q "NOT COLLECTED" /tmp/rep/summary.txt'
bad bsdtar "exit 1"; c "without the zip program: a .tar.gz" 'rep && ls $SD/RobustBoot-report-1.tar.gz && [ ! -e $SD/RobustBoot-report-1.zip ]'
bad df "exit 1"; c "no storage to save it on: said, the texts are there" 'rep && grep -q "^nosave" /tmp/rep/status && [ -s /tmp/rep/summary.txt ]'
mkdir -p /tmp/.rb-report.old; echo 999999 > /tmp/.rb-report.old/pid; c "what a killed one left is cleared" 'rep && ! ls -d /tmp/.rb-report.*'; rm -rf /tmp/rep $SD/RobustBoot-report-*
t "a plugin that may read it" $D addon-add /tmp/report.zip $OWN; go $OWN/reporter; c "  it sees the report, and cannot change it" 'grep -qx "report 1 0" /tmp/lines'; c "  and no more than that" '! grep "^bad" /tmp/lines'; off; c "one without the right does not" 'go $OWN/probe; grep -qx "report 0 0" /tmp/lines'; off; $D addon $OWN/reporter remove >/dev/null 2>&1
printf X | dd of=$OWN/probe/addon.img bs=1 seek=20000 conv=notrunc 2>/dev/null; go $OWN/probe; c "changed on the storage: not started" 'grep -q "damaged" /tmp/errs && ! grep -q ^root /tmp/lines'; exec 9>&-
t "switch it off" $D addon $ONSD/probe off; go $ONSD/probe; c "  not started" 'grep -q "switched off" /tmp/errs'; exec 9>&-; t "and on" $D addon $ONSD/probe on; c "  it is on" '[ ! -e $ONSD/probe/disable ]'
WANT=no t "remove something that is no plugin: refused" $D addon $SD/Download remove; WANT=no t "or outside" $D addon /rb/keys remove
t "remove it" $D addon $ONSD/probe remove; c "  gone, the download stays" '[ ! -e $ONSD/probe ] && [ -f $SD/Download/from-probe ]'; t "the other one too" $D addon $OWN/probe remove
if [ -f /tmp/real.zip ]; then
    cp /tmp/own.gpg /rb/keys/addons.gpg; $A look /tmp/real.zip | sed "s/^/      /"; id=$($A look /tmp/real.zip | sed -n 's/^id=//p')
    c "a real one: signed for RobustBoot" 'is real.zip signature=signed && ! no real.zip .'; t "  added" $D addon-add /tmp/real.zip $OWN
    rm -f /tmp/in /tmp/lines; mkfifo /tmp/in; : > /tmp/fr; echo $SD/Download > /tmp/fo; $A start $OWN/$id /tmp/fr /tmp/fo --paced --framed --size 706x1066 --place "SD card, Download" < /tmp/in > /tmp/lines 2>/tmp/errs & P=$!; exec 9> /tmp/in
    c "  it draws" 'w ^frame'; echo shown >&9; echo "go https://example.com/" >&9; c "  and opens a page from the internet, all its parts locked in" 'w "^page Example Domain" && w ^ready'; sleep 2; sed "s/^/      /" /tmp/errs /tmp/lines | sort | uniq -c | head -20
    off
fi
T
cp $W/own.gpg $R/tmp/own.gpg
# not a plain chroot: the kernel gives no user namespace inside one, and on the phone it is the real root
CACHE=$L CARD=$C unshare -m --propagation private sh -c 'cd "$1" && mount --move . / && exec chroot . $OLD /rb/bin/busybox sh /tmp/t.sh' - $R; tail -15 $R/tmp/rb-op.log | cut -c1-200 > /dev/null
if [ -s $R/tmp/fr ]; then cp $R/tmp/fr /v/addon-frame.raw; fi   # the last picture a real one drew
