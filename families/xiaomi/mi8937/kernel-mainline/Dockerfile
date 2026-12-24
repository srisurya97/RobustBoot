# Build environment for the mainline kernel: the 4.19 one (tools/kernel/Dockerfile, untouched) and Rust, because
# Linux 7.4 has Android's Binder only in Rust. docker build -t robustboot-kernel-mainline:1 families/xiaomi/mi8937/kernel-mainline
FROM robustboot-kernel:1
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      rustc rust-src bindgen libclang-19-dev python3-dev \
    && rm -rf /var/lib/apt/lists/*
