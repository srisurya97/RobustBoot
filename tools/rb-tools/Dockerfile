# rb-tools build environment: Alpine (musl) produces fully static binaries.
# On an arm64 host (Apple Silicon) this runs natively and builds aarch64 binaries directly.
FROM alpine:3.22

RUN apk add --no-cache \
      build-base linux-headers musl-dev bsd-compat-headers \
      autoconf automake libtool pkgconf gettext-dev bison flex \
      cmake meson ninja perl python3 \
      curl ca-certificates xz bzip2 zstd tar gzip patch file bash git \
      zlib-dev zlib-static popt-dev popt-static \
      ncurses-dev ncurses-static

WORKDIR /work
