#!/usr/bin/env bash
# Build rb-ui (static, musl) inside the rb-tools container; optionally render snapshots.
#   MODEL=/path/model.txt SNAPSHOT=/dist/dir  -> also writes one PNG per screen
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
DL=/work/dl; SRC=/work/src; OBJ=/work/obj/rb-ui; OUT=${OUT:-/work/rb-ui}
read -r _ VER URL SHA < <(grep '^lvgl ' "$HERE/versions.lock")
mkdir -p "$DL" "$SRC" "$OBJ" "$OUT"
F=$DL/lvgl-$VER.tar.gz
[ -s "$F" ] || curl -fsSL -o "$F" "$URL"
echo "$SHA  $F" | sha256sum -c - >/dev/null || { echo "lvgl tarball sha256 mismatch"; exit 1; }
L=$SRC/lvgl-$VER
[ -d "$L" ] || tar -xzf "$F" -C "$SRC"

CFLAGS="-march=${RB_TOOLS_MARCH:-armv8-a} -ffunction-sections -fdata-sections -DLV_CONF_INCLUDE_SIMPLE -I$HERE -I$L -I$HERE/src"
# Compile LVGL once per config (objects cached in the work volume), then our sources every time
# LVGL at -O3: it draws every pixel in software (scrolling); our own code at -Os
LVOPT=-O3
STAMP=$OBJ/.stamp-$VER-$( (cat "$HERE/lv_conf.h"; echo "$CFLAGS $LVOPT") | sha256sum | cut -c1-12)
if [ ! -f "$STAMP" ]; then
  rm -rf "$OBJ"; mkdir -p "$OBJ"
  find "$L/src" -name '*.c' | xargs -P"$(nproc)" -I{} sh -c 'o='"$OBJ"'/$(echo "{}" | md5sum | cut -c1-16).o; gcc '"$CFLAGS $LVOPT"' -w -c "{}" -o "$o"'
  touch "$STAMP"
fi
# The screen remote's page (src/remote.html) as a C string
sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$/\\n"/' "$HERE/src/remote.html" > "$OUT/remote_page.h"
# RB_VERSION / RB_BUILD come from the caller (tools/ui/preview.sh: the VERSION file and git)
gcc $CFLAGS -I"$OUT" -Os -Wall -Wextra -Werror -Wno-unused-parameter -DRB_VERSION="\"${RB_VERSION:-dev}\"" \
  -DRB_BUILD="\"${RB_BUILD:-local build}\"" -c "$HERE"/src/*.c
mv ./*.o "$OUT/" 2>/dev/null || true
gcc -static -Wl,--gc-sections -o "$OUT/rb-ui" "$OUT"/*.o "$OBJ"/*.o -lz -lm -lpthread
strip "$OUT/rb-ui"; rm -f "$OUT"/*.o
file "$OUT/rb-ui" | sed 's/,.*statically/ ... statically/'
ls -la "$OUT/rb-ui" | awk '{print "size:", $5}'
if [ -n "${MODEL:-}" ] && [ -n "${SNAPSHOT:-}" ]; then
  mkdir -p "$SNAPSHOT"; "$OUT/rb-ui" --model "$MODEL" --snapshot "$SNAPSHOT" ${RB_UI_ARGS:-}
fi
