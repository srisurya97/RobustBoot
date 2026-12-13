# Kernel build environment for Mi-Thorium msm-4.19 (santoni / Mi8937).
# Runs natively on arm64 hosts (Apple Silicon Docker) and on x86_64 hosts (GitHub Actions).
FROM debian:trixie

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      clang-19 lld-19 llvm-19 \
      gcc-arm-linux-gnueabi binutils-arm-linux-gnueabi \
      gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu \
      make bc bison flex libssl-dev libelf-dev python3 git cpio kmod rsync \
      ca-certificates curl xz-utils gzip lz4 file \
    && rm -rf /var/lib/apt/lists/* \
    && for t in clang clang++ ld.lld llvm-ar llvm-nm llvm-objcopy llvm-objdump llvm-strip llvm-readelf llvm-as llvm-ranlib; do \
         ln -sf /usr/bin/$t-19 /usr/local/bin/$t; done

WORKDIR /work
