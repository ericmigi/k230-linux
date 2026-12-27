#!/bin/bash
# Assemble debian.img.gz again after a change under packaging/debian, without building buildroot.
# Takes minutes and runs on any Docker host, also Apple Silicon.
#
# Usage: tools/debian-rebuild.sh seed.tar.zst [output-dir]
#
# seed.tar.zst comes from tools/hetzner-build.sh. It holds the kernel, modules and bootloader of
# that build, so a change to the kernel, U-Boot or buildroot-overlay packages needs a full build.
# The image and the downloaded vendor rootfs (kept for the next run) go to output-dir, default
# ./k230-images.
set -euo pipefail

SEED=$(realpath "$1")
OUT=${2:-$PWD/k230-images}
mkdir -p "$OUT" && OUT=$(realpath "$OUT")
cd "$(dirname "$0")/.."
CONF=k230_canmv_01studio_defconfig

# The image only needs to run distribution.sh; riscv64 binaries in the chroot run under qemu-user.
docker build -q -t k230-debian-rebuild - <<'DOCKERFILE'
FROM ubuntu:22.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    qemu-user-static binfmt-support kmod parted curl wget ca-certificates e2fsprogs fakeroot bc \
    python3 make rsync unzip xz-utils gzip zstd cpio file sudo gpg dpkg-dev util-linux && \
    rm -rf /var/lib/apt/lists/*
DOCKERFILE
# Work on the container's own file system: a macOS bind mount folds case, which loses kernel
# modules whose names differ only in case.
docker run --rm --privileged -v "$PWD":/repo:ro -v "$SEED":/seed.tar.zst:ro -v "$OUT":/out \
  -e CONF="$CONF" k230-debian-rebuild bash -euo pipefail -c '
    mkdir /sdk && cd /sdk
    cp -a /repo/buildroot-overlay /repo/packaging /repo/tools .
    tar -I zstd -xf /seed.tar.zst
    images=output/$CONF/images
    [ ! -f /out/debian13.tar.gz ] || cp /out/debian13.tar.gz $images/
    K230_KERNEL_CONTEXT=/sdk/output/$CONF/kernel-context.json \
      buildroot-overlay/board/canaan/k230-soc/distribution/distribution.sh debian output/$CONF
    cp $images/debian13.tar.gz $images/debian.img.gz /out/'
ls -la "$OUT/debian.img.gz"
