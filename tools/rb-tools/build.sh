#!/usr/bin/env bash
# Build rb-tools: static userspace tools for one CPU target (RB_TOOLS_ARCH/RB_TOOLS_MARCH, from the device profile) from upstream sources (see docs/workflow/RB-TOOLS.md).
# Runs inside the rb-tools Alpine container.
#   ONLY="zstd xz"   build only these recipes (dependencies must already be in $DEPS)
# Output: $OUT/bin/*, $OUT/etc/*, $OUT/licenses/*, $OUT/MANIFEST.txt, and $DIST/rb-tools-$RB_TOOLS_ARCH-$RB_TOOLS_MARCH.tar.zst
# The container's own architecture is the target: rb-tools are built natively (an arm64 Docker host for aarch64).
set -euo pipefail

LOCK=${LOCK:-/rbtools/versions.lock}
DL=/work/dl; SRCROOT=/work/src; DEPS=/work/deps; OUT=/work/rb-tools; DIST=${DIST:-/dist}
RB_TOOLS_ARCH=${RB_TOOLS_ARCH:-aarch64}; RB_TOOLS_MARCH=${RB_TOOLS_MARCH:-armv8-a}
[ "$(uname -m)" = "$RB_TOOLS_ARCH" ] || { echo "this container is $(uname -m), not $RB_TOOLS_ARCH (use docker --platform)"; exit 1; }
JOBS=${JOBS:-$(nproc)}
mkdir -p "$DL" "$SRCROOT" "$DEPS"/{bin,lib,include} "$OUT"/{bin,etc,licenses} "$DIST"

export CFLAGS="-Os -march=$RB_TOOLS_MARCH -ffunction-sections -fdata-sections"
export CXXFLAGS="$CFLAGS"
export CPPFLAGS="-I$DEPS/include"
export LDFLAGS="-static -L$DEPS/lib -Wl,--gc-sections"
export PKG_CONFIG="pkg-config --static"
export PKG_CONFIG_PATH="$DEPS/lib/pkgconfig"
SCC="gcc -static"; SCXX="g++ -static"
# libtool eats "-static" (it means "static libtool libs" to it); -all-static at make time gives a fully static program
LTMAKE(){ make -j"$JOBS" LDFLAGS="$LDFLAGS -all-static" "$@"; }

log(){ printf '\n=== %s\n' "$*"; }
ver(){ awk -v n="$1" '$1==n{print $2}' "$LOCK"; }
url(){ awk -v n="$1" '$1==n{print $3}' "$LOCK"; }
pin(){ awk -v n="$1" '$1==n{print $4}' "$LOCK"; }

# Download (cached), verify the pinned sha256 or report it for pinning, then unpack into a fresh dir
fetch(){
  local n=$1 u f sum want
  u=$(url "$n"); f="$DL/${n}-$(ver "$n")-${u##*/}"
  [ -s "$f" ] || curl -fsSL --retry 3 -o "$f" "$u"
  sum=$(sha256sum "$f" | cut -d' ' -f1); want=$(pin "$n")
  if [ "$want" != "-" ] && [ "$want" != "$sum" ]; then echo "SHA256 MISMATCH for $n: got $sum want $want"; exit 1; fi
  echo "$n $(ver "$n") $sum" >> "$DIST/sha256-seen.txt"
  rm -rf "$SRCROOT/$n"; mkdir -p "$SRCROOT/$n"
  tar -xf "$f" -C "$SRCROOT/$n" --strip-components=1
  cd "$SRCROOT/$n"
}
licenses(){ local n=$1; mkdir -p "$OUT/licenses/$n"; for f in COPYING* LICENSE* LICENCE* NOTICE* COPYRIGHT* README.licensing Documentation/licenses; do [ -e "$f" ] && cp -r "$f" "$OUT/licenses/$n/"; done; true; }
put(){ for b in "$@"; do install -m755 "$b" "$OUT/bin/"; done; }

# Recipes: libraries first
r_zstd(){ fetch zstd
  make -j"$JOBS" -C lib libzstd.a
  make -C lib install-static install-includes install-pc PREFIX="$DEPS"
  make -j"$JOBS" -C programs zstd CC="$SCC" HAVE_ZLIB=0 HAVE_LZMA=0 HAVE_LZ4=0
  put programs/zstd; licenses zstd; }

r_xz(){ fetch xz
  ./configure -q --prefix="$DEPS" --disable-shared --enable-static --disable-nls --disable-doc --disable-scripts CC="$SCC"
  LTMAKE >/dev/null; make install >/dev/null
  put "$DEPS/bin/xz"; licenses xz; }

r_lz4(){ fetch lz4
  make -j"$JOBS" -C lib liblz4.a
  make -C lib install PREFIX="$DEPS" BUILD_SHARED=no >/dev/null
  make -j"$JOBS" -C programs lz4 CC="$SCC"
  put programs/lz4; licenses lz4; }

r_bzip2(){ fetch bzip2
  make -j"$JOBS" CC="$SCC" CFLAGS="$CFLAGS -D_FILE_OFFSET_BITS=64" libbz2.a bzip2
  install -m644 libbz2.a "$DEPS/lib/"; install -m644 bzlib.h "$DEPS/include/"
  put bzip2; licenses bzip2; }

r_utillinux(){ fetch utillinux
  # Not built: findmnt and blkdiscard have no --enable switch, and --disable-all-programs forces them off.
  # blkdiscard comes from busybox; findmnt isn't needed (read /proc/self/mountinfo). fdisk+sfdisk+cfdisk are one switch; "=check" builds those whose needs are met (cfdisk needs ncurses: skipped).
  # Unknown --enable-* options only WARN, so the recipe checks below that every wanted program was built.
  ./configure -q --prefix="$DEPS" --disable-shared --enable-static --disable-nls \
    --disable-all-programs --enable-libuuid --enable-libblkid --enable-libmount --enable-libsmartcols --enable-libfdisk \
    --enable-blkid --enable-lsblk --enable-wipefs --enable-fdisks=check --enable-losetup \
    --enable-mount --enable-partx --enable-hexdump \
    --without-python --without-systemd --without-udev --without-readline --without-tinfo \
    --without-ncurses --without-ncursesw --without-cap-ng --without-libmagic --without-econf \
    --disable-makeinstall-chown --disable-makeinstall-setuid --disable-bash-completion \
    --disable-asciidoc --disable-poman --disable-liblastlog2 --disable-pylibmount CC="$SCC"
  LTMAKE >/dev/null; make install >/dev/null
  for b in blkid lsblk wipefs sfdisk fdisk losetup mount umount partx hexdump; do
    found=
    for d in "$DEPS/sbin" "$DEPS/bin"; do [ -x "$d/$b" ] && { put "$d/$b"; found=1; break; }; done
    [ -n "$found" ] || { echo "util-linux: $b was not built"; return 1; }
  done
  licenses utillinux; }

r_e2fsprogs(){ fetch e2fsprogs
  ./configure -q --prefix="$DEPS" --disable-nls --disable-fuse2fs --disable-uuidd --disable-libuuid --disable-libblkid \
    --disable-fsck --disable-e2initrd-helper --without-libarchive --disable-elf-shlibs CC="$SCC"
  make -j"$JOBS" >/dev/null
  put misc/mke2fs e2fsck/e2fsck resize/resize2fs misc/tune2fs misc/dumpe2fs debugfs/debugfs \
      misc/chattr misc/lsattr misc/e2image misc/e2freefrag misc/filefrag misc/badblocks
  licenses e2fsprogs; }

r_f2fstools(){ fetch f2fstools
  ./autogen.sh >/dev/null 2>&1
  # musl provides lseek64 only as a macro (-> lseek, off_t is 64-bit); without this, configure enables
  # f2fs's own lseek64 fallback, which the macro turns into a conflicting second definition of lseek
  ./configure -q --prefix="$DEPS" --disable-shared --enable-static --without-selinux --without-blkid \
    --without-lzo2 --without-lz4 CC="$SCC" CFLAGS="$CFLAGS -D_LARGEFILE64_SOURCE" ac_cv_func_lseek64=yes
  LTMAKE >/dev/null
  put mkfs/mkfs.f2fs fsck/fsck.f2fs tools/f2fs_io/f2fs_io
  licenses f2fstools; }

r_erofsutils(){ fetch erofsutils
  ./autogen.sh >/dev/null 2>&1
  ./configure -q --prefix="$DEPS" --disable-fuse --without-selinux --enable-lz4 --with-lz4-incdir="$DEPS/include" \
    --with-lz4-libdir="$DEPS/lib" --enable-lzma --with-libzstd CC="$SCC"
  LTMAKE >/dev/null
  put mkfs/mkfs.erofs fsck/fsck.erofs dump/dump.erofs
  licenses erofsutils; }

r_dosfstools(){ fetch dosfstools
  ./configure -q --enable-compat-symlinks CC="$SCC"
  make -j"$JOBS" >/dev/null
  put src/mkfs.fat src/fsck.fat src/fatlabel
  licenses dosfstools; }

r_exfatprogs(){ fetch exfatprogs
  [ -x configure ] || autoreconf -fi >/dev/null 2>&1
  ./configure -q CC="$SCC"
  LTMAKE >/dev/null
  put mkfs/mkfs.exfat fsck/fsck.exfat tune/tune.exfat label/exfatlabel dump/dump.exfat
  licenses exfatprogs; }

r_gptfdisk(){ fetch gptfdisk
  make -j"$JOBS" sgdisk gdisk fixparts CXX="$SCXX" CXXFLAGS="$CXXFLAGS $CPPFLAGS -D_FILE_OFFSET_BITS=64" \
    LDFLAGS="$LDFLAGS" LDLIBS="-luuid -lpopt"
  put sgdisk gdisk fixparts; licenses gptfdisk; }

r_libarchive(){ fetch libarchive
  ./configure -q --prefix="$DEPS" --disable-shared --enable-static --without-openssl --without-xml2 --without-expat \
    --without-nettle --without-mbedtls --without-libb2 --with-zlib --with-bz2lib --with-lzma --with-zstd --with-lz4 CC="$SCC"
  LTMAKE >/dev/null
  put bsdtar bsdcpio bsdcat bsdunzip; licenses libarchive; }

# Legacy (x_tables) iptables only: the 4.19 kernels RobustBoot runs on have it, nftables would need libmnl+libnftnl.
# One program; call it as "xtables-legacy-multi iptables ..." or "... ip6tables ...". Used by rbd to block adb peers.
r_iptables(){ fetch iptables
  ./configure -q --prefix=/usr --disable-shared --enable-static --disable-nftables --disable-libipq --disable-devel CC="$SCC"
  LTMAKE >/dev/null
  put iptables/xtables-legacy-multi; licenses iptables; }

# kexec: the boot menu starts the chosen system's kernel directly. No zlib/lzma: kernels are unpacked first.
r_kexectools(){ fetch kexectools
  ./configure -q --prefix=/usr --without-zlib --without-lzma --without-xen CC="$SCC"
  make -j"$JOBS" >/dev/null
  put build/sbin/kexec; licenses kexectools; }

# gpgv: checks the signatures of system images (Ubuntu Touch's system-image archives) against their publisher's keys.
# Classic GnuPG 1.4: no library dependencies, and only gpgv is built (verification, no keys made or used to sign).
r_gnupg1(){ fetch gnupg1
  ./configure -q --disable-nls --disable-asm --disable-card-support --disable-agent-support --disable-photo-viewers \
    --disable-keyserver-helpers --disable-ldap --disable-hkp --disable-finger --disable-generic --without-libcurl \
    --without-readline --disable-exec CC="$SCC" CFLAGS="$CFLAGS -fcommon" >/dev/null
  make -j"$JOBS" -C util >/dev/null; make -j"$JOBS" -C mpi >/dev/null; make -j"$JOBS" -C cipher >/dev/null
  make -j"$JOBS" -C zlib >/dev/null 2>&1 || true; make -j"$JOBS" -C g10 gpgv >/dev/null
  put g10/gpgv; licenses gnupg1; }

# Wi-Fi: wpa_supplicant (WPA/WPA2-PSK and open networks, nl80211) and wpa_cli, on a static libnl. Its own internal
# crypto: no OpenSSL. No EAP (enterprise) and no WPA3-SAE (internal crypto has no elliptic curves).
r_libnl(){ fetch libnl
  ./configure -q --prefix="$DEPS" --enable-static --disable-shared --disable-cli --disable-debug CC="$SCC"
  make -j"$JOBS" >/dev/null && make install >/dev/null
  licenses libnl; }
r_wpasupplicant(){ fetch wpasupplicant
  cd wpa_supplicant
  cat > .config <<'CFG'
CONFIG_DRIVER_NL80211=y
CONFIG_LIBNL32=y
CONFIG_CTRL_IFACE=y
CONFIG_BACKEND=file
CONFIG_NO_CONFIG_BLOBS=y
CONFIG_TLS=internal
CONFIG_CRYPTO=internal
CONFIG_INTERNAL_LIBTOMMATH=y
CONFIG_NO_RANDOM_POOL=y
CONFIG_GETRANDOM=y
CONFIG_IEEE80211N=y
CONFIG_IEEE80211AC=y
CONFIG_DEBUG_FILE=y
CFG
  make -j"$JOBS" CC="$SCC" EXTRA_CFLAGS="$CFLAGS $CPPFLAGS -I$DEPS/include/libnl3" \
       LDFLAGS="$LDFLAGS" LIBS="-L$DEPS/lib -lnl-genl-3 -lnl-3 -lpthread -lm" LIBS_c="" >/dev/null
  put wpa_supplicant wpa_cli
  cd .. && licenses wpasupplicant; }

# adbd for plain Linux (patches/adbd/README.md): Ubuntu's android-tools + its patches + Buildroot's, auth stubbed
r_adbd(){ fetch adbddeb; local deb=$PWD
  fetch adbd
  mkdir -p debian && cp -r "$deb/." debian/   # the Debian tarball's debian/ (unpacked one level down by fetch)
  for p in $(cat debian/patches/series); do patch -s -p1 < "debian/patches/$p"; done
  for p in /rbtools/patches/adbd/0*.patch; do patch -s -p1 < "$p"; done
  cp /rbtools/patches/adbd/auth-stub.c core/adbd/adb_auth_client.c
  mkdir -p b && cd b
  make -j"$JOBS" -f ../debian/makefiles/adbd.mk SRCDIR=.. CC="$SCC" CFLAGS="$CFLAGS" LDFLAGS="$LDFLAGS" \
       LIBS="-lpthread -lz -lcrypt"
  put adbd
  cd .. && mkdir -p "$OUT/licenses/adbd" && cp debian/copyright "$OUT/licenses/adbd/"; }

r_busybox(){ fetch busybox
  make defconfig >/dev/null
  sed -i -e 's/^# CONFIG_STATIC is not set/CONFIG_STATIC=y/' \
         -e 's/^CONFIG_TC=y/# CONFIG_TC is not set/' \
         -e 's/^CONFIG_FEATURE_MOUNT_NFS=y/# CONFIG_FEATURE_MOUNT_NFS is not set/' \
         -e 's/^CONFIG_FEATURE_INETD_RPC=y/# CONFIG_FEATURE_INETD_RPC is not set/' .config
  { yes "" || true; } | make oldconfig >/dev/null   # yes(1) dies of SIGPIPE when make stops reading; not an error
  make -j"$JOBS" EXTRA_CFLAGS="$CFLAGS" >/dev/null
  put busybox; licenses busybox; }

# Our 4.19-safe mke2fs profile (docs/workflow/RB-TOOLS.md, C4)
write_mke2fs_conf(){ cat > "$OUT/etc/mke2fs.conf" <<'EOF'
# rb-tools mke2fs.conf: on-disk features limited to what Linux 4.19 supports.
# Excluded: orphan_file (5.15+), casefold (5.2+), stable_inodes (5.5+).
[defaults]
	base_features = sparse_super,large_file,filetype,resize_inode,dir_index,ext_attr
	default_mntopts = acl,user_xattr
	enable_periodic_fsck = 0
	blocksize = 4096
	inode_size = 256
	inode_ratio = 16384

[fs_types]
	ext3 = {
		features = has_journal
	}
	ext4 = {
		features = has_journal,extent,huge_file,flex_bg,metadata_csum,64bit,dir_nlink,extra_isize
	}
	small = {
		inode_ratio = 4096
	}
	floppy = {
		inode_ratio = 8192
	}
EOF
}

ALL="zstd xz lz4 bzip2 utillinux e2fsprogs f2fstools erofsutils dosfstools exfatprogs gptfdisk libarchive iptables kexectools gnupg1 libnl wpasupplicant adbd busybox"
: > "$DIST/sha256-seen.txt"
for r in ${ONLY:-$ALL}; do
  log "$r $(ver "$r")"
  # Not "( r ) || ...": bash disables set -e inside the left side of ||, which hid failing steps
  mkdir -p /work/logs
  set +e; ( set -ex; "r_$r" ) > "/work/logs/$r.log" 2>&1; rc=$?; set -e
  if [ $rc -ne 0 ]; then echo "RECIPE FAILED: $r (exit $rc), last lines of /work/logs/$r.log:"; tail -25 "/work/logs/$r.log" | sed 's/^/    /'; FAILED="${FAILED:-} $r"; fi
done
write_mke2fs_conf

cd "$OUT"
strip --strip-all bin/* 2>/dev/null || true
{ echo "# rb-tools manifest  (built $(date -u +%FT%TZ), alpine $(cat /etc/alpine-release))"
  for b in bin/*; do printf '%-22s %9s  %s  %s\n' "${b#bin/}" "$(stat -c %s "$b")" "$(sha256sum "$b" | cut -c1-16)" \
      "$(file -b "$b" | grep -oE 'ARM aarch64|ARM, EABI5|statically linked|dynamically linked' | tr '\n' ' ')"; done
  echo; echo "# versions"; grep -vE '^#' "$LOCK" | awk '{print $1, $2}'
} > MANIFEST.txt
tar -C /work -cf - rb-tools | zstd -19 -q -o "$DIST/rb-tools-$RB_TOOLS_ARCH-$RB_TOOLS_MARCH.tar.zst" -f
cp MANIFEST.txt "$DIST/"
cat MANIFEST.txt
# Gate (rule C2): no binary may need a dynamic loader
DYN=""
for b in bin/*; do if readelf -l "$b" 2>/dev/null | grep -q "Requesting program interpreter"; then DYN="$DYN ${b#bin/}"; fi; done
[ -z "$DYN" ] || { echo; echo "NOT STATIC:" $DYN; FAILED="${FAILED:-} not-static"; }
[ -z "${FAILED:-}" ] || { echo; echo "FAILED RECIPES:${FAILED}"; exit 2; }
