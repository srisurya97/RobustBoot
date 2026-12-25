# rb-f2fs-shrink

Shrinks a **mounted** f2fs filesystem in place with the kernel's own resize (`F2FS_IOC_RESIZE_FS`), keeping its files.
Build (static, aarch64, on an arm64 host):

    docker run --rm -v "$PWD":/s -w /s alpine:3.22 sh -c \
      'apk add -q build-base linux-headers && gcc -static -O2 -Wall -Werror -o rb-f2fs-shrink rb-f2fs-shrink.c'

Then: unmount, `fsck.f2fs -f`, and only then make the partition smaller. Tested on a phone 2026-12-14 (see
docs/history/TESTS.md).
