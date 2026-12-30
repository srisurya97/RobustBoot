# rb-img.sh: Android boot images, read by rb-do.sh, rb-kexec-boot.sh and rb-model.sh (". /system/bin/rb-img.sh"; BB = busybox).
# A boot image can be two: a second bootloader made as a small boot image (lk2nd), and the system's own image 512 KiB
# behind its start, where that bootloader looks for it. Everything here finds the system's own by itself.
IMG_BEHIND=524288
img_u32() { $BB od -An -tu4 -j"$2" -N4 "$1" 2>/dev/null | tr -d ' \n'; }
put32() { printf "$(printf '\\%03o\\%03o\\%03o\\%03o' $(($3 & 255)) $((($3 >> 8) & 255)) $((($3 >> 16) & 255)) $((($3 >> 24) & 255)))" |
    $BB dd of=$1 bs=1 seek=$2 conv=notrunc 2>/dev/null; }
img_at() { [ "$($BB dd if="$1" bs=512 skip=$(($2 / 512)) count=1 2>/dev/null | $BB head -c 8 | tr -d '\000')" = "ANDROID!" ]; }   # file offset
img_head() {   # file offset: its sizes. Old bootloaders use the version field for something else: only 1 and 2 count
    I_ks=$(img_u32 "$1" $(($2 + 8))); I_rs=$(img_u32 "$1" $(($2 + 16))); I_ss=$(img_u32 "$1" $(($2 + 24)))
    I_ps=$(img_u32 "$1" $(($2 + 36))); I_hv=$(img_u32 "$1" $(($2 + 40))); I_xs=0; I_ds=0
    case $I_ps in 2048|4096|8192|16384|32768|65536|131072) ;; *) return 1 ;; esac
    case $I_hv in 1|2) I_xs=$(img_u32 "$1" $(($2 + 1632))) ;; esac   # recovery_dtbo
    [ "$I_hv" != 2 ] || I_ds=$(img_u32 "$1" $(($2 + 1648)))           # the device trees
}
img_up() { echo $((($1 + I_ps - 1) / I_ps * I_ps)); }
img_len_at() {
    img_head "$1" $2 || return 1
    echo $((I_ps + $(img_up $I_ks) + $(img_up $I_rs) + $(img_up $I_ss) + $(img_up $I_xs) + $(img_up $I_ds)))
}
img_start() {   # file: where the system's own image begins: 0, or behind a second bootloader
    if img_at "$1" 0 && _il=$(img_len_at "$1" 0) && [ "$_il" -le $IMG_BEHIND ] && img_at "$1" $IMG_BEHIND; then echo $IMG_BEHIND; else echo 0; fi
}
img_bytes() {   # file: the whole image's real length, a second bootloader in front included
    _ib=$(img_start "$1"); _il=$(img_len_at "$1" $_ib) || return 1
    echo $((_ib + _il))
}
img_part() {   # file, offset in pages, bytes: that much of it
    $BB dd if="$1" bs=$I_ps skip=$2 count=$((($3 + I_ps - 1) / I_ps)) 2>/dev/null | $BB dd bs=1048576 count=$3 iflag=count_bytes,fullblock 2>/dev/null
}
img_zeros() { [ $(($1 % I_ps)) = 0 ] || $BB head -c $((I_ps - $1 % I_ps)) /dev/zero; }
img_plain() {   # file out: the system's own image alone, header v0: v2's device trees go where v0 has them, after the kernel
    _ip=$(img_start "$1"); img_head "$1" $_ip || return 1
    _p0=$((_ip / I_ps)); _pr=$((_p0 + 1 + (I_ks + I_ps - 1) / I_ps)); _ps=$((_pr + (I_rs + I_ps - 1) / I_ps))
    _pd=$((_ps + (I_ss + I_ps - 1) / I_ps + (I_xs + I_ps - 1) / I_ps)); _nk=$((I_ks + I_ds))
    {   img_part "$1" $_p0 $I_ps
        img_part "$1" $((_p0 + 1)) $I_ks; [ $I_ds = 0 ] || img_part "$1" $_pd $I_ds; img_zeros $_nk
        img_part "$1" $_pr $I_rs; img_zeros $I_rs
        [ $I_ss = 0 ] || { img_part "$1" $_ps $I_ss; img_zeros $I_ss; }
    } > "$2" || return 1
    case $I_hv in 1|2)
        put32 "$2" 8 $_nk; put32 "$2" 40 0
        $BB dd if=/dev/zero of="$2" bs=1 seek=1632 count=28 conv=notrunc 2>/dev/null ;;
    esac
    [ "$(stat -c %s "$2")" = $((I_ps + $(img_up $_nk) + $(img_up $I_rs) + $(img_up $I_ss))) ]
}
# The phones a zip's own script allows, one a line, when this phone is not among them; nothing: it may be installed
zip_other_device() {
    _zd=$(/system/bin/unzip -p "$1" META-INF/com/google/android/updater-script 2>/dev/null | $BB head -c 1000000 | tr '\n' ' ' | tr ';' '\n' | grep '^ *assert(' |
        grep -oE 'getprop\("ro\.(product\.device|build\.product)"\) *== *"[A-Za-z0-9_.-]+"' | sed 's/.*"\([^"]*\)"$/\1/' | $BB awk '!s[$0]++')
    [ -n "$_zd" ] || return 0
    for _zp in $(getprop ro.product.device) $(getprop ro.build.product); do echo "$_zd" | grep -qxF "$_zp" && return 0; done
    echo "$_zd"
}
