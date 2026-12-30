#!/bin/bash
# Build cyberdeck_daemon, next to this script: the one of ardangelo/cyberdeck-service that the
# cyberdeck-service package 0.1+cyberdeck.5 has, with two patches. native-uart.patch adds the
# native transport (--native-uart): the link opens without the JVM and survives a reset from the
# watch. daemon.patch writes the time, zone and battery the watch sends to
# /run/cyberdeck-service/watch-status. Needs Docker.
set -euo pipefail
cd "$(dirname "$0")"
docker run --rm -v "$PWD":/out debian:trixie bash -euo pipefail -c '
    apt-get update -qq
    apt-get install -y -qq --no-install-recommends git ca-certificates patch make python3-protobuf \
        protobuf-compiler openjdk-21-jdk-headless g++-riscv64-linux-gnu gcc-riscv64-linux-gnu >/dev/null
    git clone -q https://github.com/ardangelo/cyberdeck-service /src && cd /src
    git checkout -q e4477f11c6690242d7f0a0e2c73b0643b4e5abed
    git submodule update -q --init src/nanopb
    patch -p1 < /out/native-uart.patch
    patch -p1 < /out/daemon.patch
    make -j4 cyberdeck_daemon CC=riscv64-linux-gnu-gcc CXX=riscv64-linux-gnu-g++ \
        JAVA_HOME="$(dirname "$(dirname "$(readlink -f /usr/bin/javac)")")"
    riscv64-linux-gnu-strip -o /out/cyberdeck_daemon cyberdeck_daemon'
ls -la cyberdeck_daemon
