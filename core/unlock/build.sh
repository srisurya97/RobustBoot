#!/usr/bin/env bash
# The unlock module's programs (docs/design/UNLOCK.md), with the Android NDK: they run beside an installed Android's own libraries.
#   core/unlock/build.sh [output folder]           default ../build/unlock, where make-image.sh takes them from
#   NDK=<folder>                                   default: the newest under ~/Library/Android/sdk/ndk or $ANDROID_HOME/ndk
#   KM_DEPS=<folder with cfg/ hidl/ devlib/>       rb-km only: Keymaster's HIDL headers, and the phone's own Android libraries to
#                                                  link against (never in the image nor here); default <output>/rb-km-build
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd); OUT=${1:-$H/../../../build/unlock}; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
NDK=${NDK:-$(ls -d "${ANDROID_HOME:-$HOME/Library/Android/sdk}"/ndk/* 2>/dev/null | sort -V | tail -1)}
T=$(ls -d "$NDK"/toolchains/llvm/prebuilt/* 2>/dev/null | head -1); [ -n "$T" ] || { echo "no Android NDK (NDK=<folder>)"; exit 1; }
CC=$T/bin/aarch64-linux-android30-clang; cd "$H"
for p in rb-dmkey rb-fskey; do "$CC" -static -s -O2 -Wall -o "$OUT/$p" $p.c; done
for p in rb-gk rb-sp; do "$CC" -s -O2 -Wall -o "$OUT/$p" $p.c -ldl; done
"$CC" -O2 -Wall -shared -fPIC -o "$OUT/rb-props-shim.so" rb-props-shim.c -ldl
D=${KM_DEPS:-$OUT/rb-km-build}
if [ -d "$D/devlib" ]; then
    "$CC++" -O2 -std=c++17 -fPIE -pie -I"$D/cfg" -I"$D/hidl/gen" -I"$D/hidl/sysinc" -nostdlib++ -nostdinc++ -I"$T/sysroot/usr/include/c++/v1" rb-km.cpp \
        "$D"/devlib/{android.hardware.keymaster@3.0,libhidlbase,libutils,libbase,libcutils,liblog,libc++}.so -Wl,--allow-shlib-undefined -o "$OUT/rb-km"
else echo "rb-km not built: no $D/devlib"; fi
ls -l "$OUT" | awk '$5 {print $5, $9}'
