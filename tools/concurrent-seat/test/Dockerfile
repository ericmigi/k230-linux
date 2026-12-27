FROM debian:trixie-slim
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends systemd-sysv gcc libc6-dev linux-libc-dev util-linux login python3-minimal && rm -rf /var/lib/apt/lists/*
