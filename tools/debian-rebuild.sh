#!/bin/bash
# Assemble debian.img.gz again after a change under packaging/debian, without building buildroot.
# Takes minutes and runs on any Docker host, also Apple Silicon.
#
# Usage: tools/debian-rebuild.sh [seed.tar.zst]
#
# seed.tar.zst comes from tools/hetzner-build.sh. It holds the kernel, modules and bootloader of
# that build, so a change to the kernel, U-Boot or buildroot-overlay packages needs a full build.
# Without an argument the seed already unpacked under output/ is used.
set -euo pipefail

cd "$(dirname "$0")/.."
CONF=k230_canmv_01studio_defconfig
[ $# -eq 0 ] || tar -I zstd -xf "$1"
[ -f "output/$CONF/kernel-context.json" ] || { echo "no seed under output/$CONF" >&2; exit 1; }

# The image only needs to run distribution.sh; riscv64 binaries in the chroot run under qemu-user.
docker build -q -t k230-debian-rebuild - <<'DOCKERFILE'
FROM ubuntu:22.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    qemu-user-static binfmt-support kmod parted curl wget ca-certificates e2fsprogs fakeroot \
    python3 make rsync unzip xz-utils gzip cpio file sudo gpg dpkg-dev util-linux && \
    rm -rf /var/lib/apt/lists/*
DOCKERFILE
docker run --rm --privileged -v "$PWD":/src -w /src \
  -e K230_KERNEL_CONTEXT="/src/output/$CONF/kernel-context.json" k230-debian-rebuild \
  buildroot-overlay/board/canaan/k230-soc/distribution/distribution.sh debian "output/$CONF"
ls -la "output/$CONF/images/debian.img.gz"
