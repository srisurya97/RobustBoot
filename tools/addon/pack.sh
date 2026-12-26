#!/usr/bin/env bash
# Packs an add-on (docs/design/ADDONS.md): a folder with its program and an addon.prop becomes one zip.
#   tools/addon/pack.sh <folder> <out.zip> [key folder]
# folder: addon.prop, and everything that is to be in the add-on beside it (LICENSES/ goes into the zip as it is).
# key folder: a GnuPG home with the key to sign with, never in a repository; without it the add-on is not signed, and RobustBoot
#   says so. tools/addon/pack.sh --new-key <key folder> <name> makes one and writes <name>'s public part to <key folder>/public.gpg.
# addon.prop is copied line by line; only sha256= is written here.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
docker build -q -t robustboot-addon "$HERE" >/dev/null
if [ "${1:-}" = --new-key ]; then
    K=${2:?key folder} N=${3:?name}; [ ! -e "$K" ] || { echo "$K is there already"; exit 1; }
    mkdir -p "$K"; chmod 700 "$K"; K=$(cd "$K" && pwd)
    # RSA: what gpgv 1.4 in RobustBoot reads. No e-mail address, no end date
    docker run --rm -v "$K:/k" robustboot-addon sh -ec 'cp -r /k /tmp/g; chmod 700 /tmp/g
        gpg --homedir /tmp/g --batch --pinentry-mode loopback --passphrase "" --quick-gen-key "$1" rsa3072 sign never 2>/dev/null
        gpgconf --homedir /tmp/g --kill all; gpg --homedir /tmp/g --export > /tmp/g/public.gpg 2>/dev/null
        rm -f /tmp/g/S.*; cp -r /tmp/g/. /k/' - "$N"
    ls "$K"; exit 0
fi
IN=$(cd "${1:?folder}" && pwd); OUT=${2:?out.zip}; K=${3:-}
[ -f "$IN/addon.prop" ] || { echo "$IN/addon.prop is missing"; exit 1; }
OUT=$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")
[ -z "$K" ] || K=$(cd "$K" && pwd)
docker run --rm -v "$IN:/in:ro" -v "$(dirname "$OUT"):/out" -v "$HERE:/tool:ro" ${K:+-v "$K:/k:ro"} robustboot-addon sh -ec '
    prop() { sed -n "s/^$1=//p" /in/addon.prop | head -1; }
    for f in addon type id name version versionCode arch start rights; do [ -n "$(prop $f)" ] || { echo "addon.prop: $f= is missing"; exit 1; }; done
    mkdir -p /w/img /w/zip; cp -r /in/. /w/img/; rm -rf /w/img/addon.prop /w/img/LICENSES
    [ -f "/w/img/$(prop start)" ] || { echo "$(prop start) (start=) is not there"; exit 1; }
    chmod -R u=rwX,go=rX /w/img; chmod 755 "/w/img/$(prop start)"
    mkfs.erofs -zlz4hc,12 -C65536 -T0 --all-root -U 00000000-0000-0000-0000-000000000000 /w/zip/addon.img /w/img >/dev/null
    { grep -v "^sha256=" /in/addon.prop; echo "sha256=$(sha256sum /w/zip/addon.img | cut -d" " -f1)"; } > /w/zip/addon.prop
    if [ -d /k ]; then
        cp -r /k /tmp/g; chmod 700 /tmp/g
        gpg --homedir /tmp/g --batch --armor --digest-algo SHA256 --detach-sign -o /w/zip/addon.prop.asc /w/zip/addon.prop 2>/dev/null
        gpgconf --homedir /tmp/g --kill all; rm -rf /tmp/g
    fi
    [ ! -d /in/LICENSES ] || cp -r /in/LICENSES /w/zip/
    mkdir -p /w/zip/META-INF/com/google/android; cp /tool/update-binary /w/zip/META-INF/com/google/android/
    cd /w/zip; find . -exec touch -d 2026-01-01 {} +; rm -f /w/o.zip
    find . -type f | sed "s#^\./##" | sort | zip -qX -9 /w/o.zip -@; cp /w/o.zip "/out/$1"' - "$(basename "$OUT")"
ls -l "$OUT" | awk '{print $NF ": " $5 " bytes"}'
