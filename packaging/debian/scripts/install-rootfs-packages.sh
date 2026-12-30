#!/bin/bash
set -Eeuo pipefail

fail()
{
    echo "install-rootfs-packages: $*" >&2
    exit 1
}

[ "$#" -eq 3 ] || fail "usage: $0 ROOTFS KERNEL_CONTEXT PUBLIC_KEY"
[ "$(id -u)" -eq 0 ] || fail "root privileges are required"
ROOTFS=$(realpath "$1")
KERNEL_CONTEXT=$(realpath "$2")
PUBLIC_KEY=$(realpath "$3")
[ -d "$ROOTFS" ] || fail "rootfs does not exist: $ROOTFS"
[ -x "$ROOTFS/bin/true" ] || fail "rootfs lacks executable /bin/true"
[ -f "$KERNEL_CONTEXT" ] || fail "kernel context is missing"
[ -f "$PUBLIC_KEY" ] || fail "public key is missing"

ABI=$(python3 - "$KERNEL_CONTEXT" <<'PY'
import json
import sys
from pathlib import Path

print(json.loads(Path(sys.argv[1]).read_text())["abi_sha256"])
PY
) || fail "cannot read kernel context"
SUITE=trixie-k230-$ABI
POLICY_RC=/usr/sbin/policy-rc.d
MOUNTS=()
QEMU_STAGED=
POLICY_BACKUP=
POLICY_OWNED=
RESOLV_BACKUP=
RESOLV_OWNED=
STATE=
cleanup()
{
    local status=$? index
    trap - EXIT INT TERM
    for ((index=${#MOUNTS[@]}-1; index>=0; index--)); do
        if ! umount -R "${MOUNTS[$index]}"; then
            echo "install-rootfs-packages: cannot unmount ${MOUNTS[$index]}; leaving staging intact" >&2
            exit 1
        fi
    done
    if [ -n "$POLICY_OWNED" ]; then
        rm -f "$ROOTFS$POLICY_RC"
    fi
    if [ -n "$POLICY_BACKUP" ]; then
        mv "$POLICY_BACKUP" "$ROOTFS$POLICY_RC"
    fi
    if [ -n "$QEMU_STAGED" ]; then
        rm -f "$ROOTFS$QEMU_STAGED"
    fi
    if [ -n "$RESOLV_OWNED" ]; then
        rm -f "$ROOTFS/etc/resolv.conf"
    fi
    if [ -n "$RESOLV_BACKUP" ]; then
        mv "$RESOLV_BACKUP" "$ROOTFS/etc/resolv.conf"
    fi
    if [ -n "$STATE" ]; then
        rm -rf "$STATE"
    fi
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

if ! mountpoint -q /proc/sys/fs/binfmt_misc; then
    mount -t binfmt_misc binfmt_misc /proc/sys/fs/binfmt_misc 2>/dev/null ||
        fail "cannot mount binfmt_misc; run the Debian container with --privileged"
fi
if [ ! -r /proc/sys/fs/binfmt_misc/qemu-riscv64 ]; then
    command -v update-binfmts >/dev/null 2>&1 || fail "update-binfmts is unavailable"
    update-binfmts --enable qemu-riscv64 || fail "cannot register qemu-riscv64"
fi
grep -qx enabled /proc/sys/fs/binfmt_misc/qemu-riscv64 || fail "qemu-riscv64 binfmt is disabled"
if ! chroot "$ROOTFS" /bin/true; then
    INTERPRETER=$(sed -n 's/^interpreter //p' /proc/sys/fs/binfmt_misc/qemu-riscv64)
    FLAGS=$(sed -n 's/^flags: //p' /proc/sys/fs/binfmt_misc/qemu-riscv64)
    [[ "$INTERPRETER" = /* ]] || fail "registered qemu-riscv64 handler has no absolute interpreter"
    [[ "$FLAGS" != *F* ]] || fail "registered fixed qemu-riscv64 interpreter cannot execute the staged rootfs"
    [ ! -e "$ROOTFS$INTERPRETER" ] && [ ! -L "$ROOTFS$INTERPRETER" ] ||
        fail "refusing to overwrite existing QEMU interpreter"
    QEMU=$(command -v qemu-riscv64-static || true)
    [ -n "$QEMU" ] || fail "qemu-riscv64-static is required for non-fixed binfmt registration"
    "$QEMU" -L "$ROOTFS" "$ROOTFS/bin/true" || fail "explicit qemu-riscv64 rootfs smoke test failed"
    QEMU_STAGED=$INTERPRETER
    install -D -m 0755 "$QEMU" "$ROOTFS$INTERPRETER"
    chroot "$ROOTFS" /bin/true || fail "RISC-V chroot remains unusable after staging QEMU"
fi

mount_chroot()
{
    local source=$1 destination=$2 type=${3:-}
    ! mountpoint -q "$ROOTFS$destination" || fail "refusing existing rootfs mount: $destination"
    mkdir -p "$ROOTFS$destination"
    if [ -n "$type" ]; then
        mount -t "$type" "$source" "$ROOTFS$destination"
    else
        mount --rbind "$source" "$ROOTFS$destination"
    fi
    MOUNTS+=("$ROOTFS$destination")
    [ -n "$type" ] || mount --make-rslave "$ROOTFS$destination"
}
mount_chroot proc /proc proc
mount_chroot /sys /sys
mount_chroot /dev /dev

mkdir -p "$ROOTFS/var/tmp"
STATE=$(mktemp -d "$ROOTFS/var/tmp/k230-install.XXXXXXXX")
# The archived resolver expects a running systemd-resolved, absent in a chroot.
if [ -e "$ROOTFS/etc/resolv.conf" ] || [ -L "$ROOTFS/etc/resolv.conf" ]; then
    mv "$ROOTFS/etc/resolv.conf" "$STATE/resolv.conf"
    RESOLV_BACKUP="$STATE/resolv.conf"
fi
RESOLV_OWNED=1
install -m 0644 /etc/resolv.conf "$ROOTFS/etc/resolv.conf"
if [ -e "$ROOTFS$POLICY_RC" ] || [ -L "$ROOTFS$POLICY_RC" ]; then
    mv "$ROOTFS$POLICY_RC" "$STATE/policy-rc.d"
    POLICY_BACKUP="$STATE/policy-rc.d"
fi
POLICY_OWNED=1
install -D -m 0755 /dev/stdin "$ROOTFS$POLICY_RC" <<'POLICY'
#!/bin/sh
exit 101
POLICY

install -D -m 0644 "$KERNEL_CONTEXT" "$ROOTFS/usr/share/k230/kernel-context.json"
install -D -m 0644 /dev/stdin "$ROOTFS/usr/share/k230/kernel-abi" <<<"$ABI"
install -D -m 0644 "$PUBLIC_KEY" "$ROOTFS/etc/apt/keyrings/cyberdeck-archive.asc"
mkdir -p "$ROOTFS/etc/apt/sources.list.d" "$ROOTFS/etc/apt/preferences.d"
rm -f "$ROOTFS/etc/apt/sources.list" \
    "$ROOTFS/etc/apt/sources.list.d/"*.list \
    "$ROOTFS/etc/apt/sources.list.d/"*.sources
cat > "$ROOTFS/etc/apt/sources.list.d/debian.sources" <<'APT_DEBIAN'
Types: deb
URIs: https://deb.debian.org/debian
Suites: trixie trixie-updates
Components: main
Architectures: riscv64
Signed-By: /usr/share/keyrings/debian-archive-keyring.gpg

Types: deb
URIs: https://security.debian.org/debian-security
Suites: trixie-security
Components: main
Architectures: riscv64
Signed-By: /usr/share/keyrings/debian-archive-keyring.gpg
APT_DEBIAN
cat > "$ROOTFS/etc/apt/sources.list.d/cyberdeck.sources" <<APT_CYBERDECK
Types: deb
URIs: https://ardangelo.github.io/cyberdeck-packages/
Suites: $SUITE
Components: main
Architectures: riscv64
Signed-By: /etc/apt/keyrings/cyberdeck-archive.asc C0713A2A6C3A2279E125646BFD377548A4F82392
APT_CYBERDECK
cat > "$ROOTFS/etc/apt/preferences.d/cyberdeck" <<APT_PREFERENCES
Package: cyberdeck-service k230-status-ready k230-sharp-drm k230-kernel-abi
Pin: release o=Cyberdeck,n=$SUITE
Pin-Priority: 500

Package: *
Pin: release o=Cyberdeck
Pin-Priority: -1
APT_PREFERENCES

chroot "$ROOTFS" apt-get -o APT::Update::Error-Mode=any -o Acquire::Check-Valid-Until=true update
DEBIAN_FRONTEND=noninteractive chroot "$ROOTFS" apt-get -y --no-install-recommends install \
    cyberdeck-service k230-status-ready k230-sharp-drm k230-kernel-abi \
    network-manager kbd alsa-utils tmux default-jre-headless
chroot "$ROOTFS" systemctl disable \
    systemd-networkd.service systemd-networkd-wait-online.service systemd-networkd.socket \
    wpa_supplicant.service
chroot "$ROOTFS" systemctl enable \
    NetworkManager.service cyberdeck-service.service k230-status-ready.service
# The card has no LVM, so there are no e2scrub snapshots to reap or check.
chroot "$ROOTFS" systemctl mask e2scrub_reap.service e2scrub_all.timer
# Generators with nothing to do on this board; each one delays the first unit.
# Without rc-local and sysv, /etc/rc.local and init.d-only scripts do not run.
mkdir -p "$ROOTFS/etc/systemd/system-generators"
for name in tpm2 hibernate-resume gpt-auto system-update rc-local ssh sysv; do
    ln -sf /dev/null "$ROOTFS/etc/systemd/system-generators/systemd-$name-generator"
done
install -D -m 0755 "$(dirname "$0")/../system-generators/cyberdeck-early-console" \
    "$ROOTFS/usr/lib/systemd/system-generators/cyberdeck-early-console"
for unit in cyberdeck-console.target cyberdeck-continue-boot.service k230-status-ready-early.service \
    cyberdeck-wifi-driver.service; do
    install -D -m 0644 "$(dirname "$0")/../console/$unit" "$ROOTFS/usr/lib/systemd/system/$unit"
done
install -D -m 0644 -t "$ROOTFS/usr/share/consolefonts" "$(dirname "$0")"/../console/*.psf
mkdir -p "$ROOTFS/etc/cyberdeck"
ln -sfn /usr/share/consolefonts/blinix-6x10.psf "$ROOTFS/etc/cyberdeck/console.psf"
install -D -m 0644 "$(dirname "$0")/../console/getty-font.conf" \
    "$ROOTFS/etc/systemd/system/getty@.service.d/font.conf"
install -m 0644 "$(dirname "$0")/../console/asound.conf" "$ROOTFS/etc/asound.conf"
# The base image is set to Shanghai time and Chinese time servers; use UTC and Debian's servers.
ln -sfn /usr/share/zoneinfo/Etc/UTC "$ROOTFS/etc/localtime"
sed -i -E '/^(Fallback)?NTP=/d' "$ROOTFS/etc/systemd/timesyncd.conf"
# The base image lets root, whose password is public, in over the network. Read before its own setting.
install -D -m 0644 /dev/stdin "$ROOTFS/etc/ssh/sshd_config.d/10-root-key-only.conf" <<'SSHD'
PermitRootLogin prohibit-password
SSHD
# Its SSH host keys are the same on every card, so anyone has them; each card makes its own once.
rm -f "$ROOTFS"/etc/ssh/ssh_host_*
install -D -m 0644 /dev/stdin "$ROOTFS/etc/systemd/system/ssh.service.d/host-keys.conf" <<'UNIT'
[Service]
ExecStartPre=
# Power cut while they were written leaves empty ones, which ssh-keygen would keep
ExecStartPre=/usr/bin/find /etc/ssh -maxdepth 1 -type f -name "ssh_host_*" -empty -delete
ExecStartPre=/usr/bin/ssh-keygen -A
ExecStartPre=/usr/bin/sync -f /etc/ssh
ExecStartPre=/usr/sbin/sshd -t
UNIT
TERMINAL=$(dirname "$0")/../terminal
install -m 0644 "$TERMINAL/tmux.conf" "$ROOTFS/etc/tmux.conf"
install -m 0644 "$TERMINAL/tmux-login.sh" "$ROOTFS/etc/profile.d/tmux-login.sh"
install -D -m 0755 "$TERMINAL/autologin" "$ROOTFS/usr/local/sbin/autologin"
# Time zone, clock and battery from the watch, and the native transport: the daemon of the
# cyberdeck-service package with the patches of watch-status/. It has its own path, so that an
# upgrade of the package leaves it and the options of runtime-dir.conf together.
WATCH=$(dirname "$0")/../watch-status
[ "$(chroot "$ROOTFS" dpkg-query -W -f='${Version}' cyberdeck-service)" = 0.1+cyberdeck.5-1 ] || \
    fail "cyberdeck-service changed: rebuild watch-status/cyberdeck_daemon for it"
install -D -m 0755 "$WATCH/cyberdeck_daemon" \
    "$ROOTFS/usr/lib/cyberdeck-service-native/cyberdeck_daemon"
install -m 0755 "$WATCH/cyberdeck-watch-status" "$ROOTFS/usr/lib/cyberdeck-service/"
install -D -m 0755 "$WATCH/battery" "$ROOTFS/usr/local/bin/battery"
install -m 0644 "$WATCH"/cyberdeck-watch-status.path "$WATCH"/cyberdeck-watch-status.service \
    "$ROOTFS/usr/lib/systemd/system/"
install -D -m 0644 "$WATCH/runtime-dir.conf" \
    "$ROOTFS/etc/systemd/system/cyberdeck-service.service.d/runtime-dir.conf"
chroot "$ROOTFS" systemctl enable cyberdeck-watch-status.path cyberdeck-watch-status.service
# With the default target too, raise the status line without waiting for the network.
chroot "$ROOTFS" systemctl enable k230-status-ready-early.service
# The base image grows the root partition on every boot; do it once.
install -m 0755 "$(dirname "$0")/../boot/mount_boot.sh" "$ROOTFS/opt/mount_boot.sh"
install -d "$ROOTFS/etc/systemd/system/mount_boot.service.d"
printf '[Unit]\nConditionPathExists=!/var/lib/mount_boot.resized\n' \
    > "$ROOTFS/etc/systemd/system/mount_boot.service.d/50-once.conf"
# /boot is mounted on first use and released when idle.
for unit in boot.mount boot.automount; do
    install -D -m 0644 "$(dirname "$0")/../boot/$unit" "$ROOTFS/usr/lib/systemd/system/$unit"
done
chroot "$ROOTFS" systemctl enable boot.automount
# The Cyberdeck has no camera; udev would load the ISP and sensor stack on every boot.
printf 'blacklist %s\n' vvcam_video vvcam_isp_subdev vvcam_vb vvcam_mipi vvcam_isp nonai2d \
    > "$ROOTFS/etc/modprobe.d/cyberdeck-no-camera.conf"
# Boot into the console first; cyberdeck-continue-boot starts the rest of the system after it.
chroot "$ROOTFS" systemctl set-default cyberdeck-console.target
# Power is cut without a shutdown, so the journal is found unclean on every boot: keep it small.
install -d "$ROOTFS/etc/systemd/journald.conf.d"
printf '[Journal]\nSystemMaxUse=50M\n' > "$ROOTFS/etc/systemd/journald.conf.d/50-cyberdeck.conf"
# The watch cuts the power 8 s after Linux starts to halt: stop waiting for services before that
install -d "$ROOTFS/etc/systemd/system/poweroff.target.d"
printf '[Unit]\nJobTimeoutSec=5s\n' > "$ROOTFS/etc/systemd/system/poweroff.target.d/50-cyberdeck.conf"
# Factory self-test: runs only on a card holding /etc/cyberdeck/factory-selftest, and there
# holds k230-status-ready back until it passes; elsewhere it is skipped at boot
SELFTEST=$(realpath "$(dirname "$0")/../factory-selftest")
(cd "$SELFTEST" && find . -type f) | while read -r f; do
    install -D -o root -g root -m "$(stat -c %a "$SELFTEST/$f")" "$SELFTEST/$f" "$ROOTFS/${f#./}"
done
chroot "$ROOTFS" systemctl enable cyberdeck-selftest.service
chroot "$ROOTFS" dpkg-query -W -f='${Package} ${Version} ${Architecture}\n' \
    cyberdeck-service k230-status-ready k230-sharp-drm k230-kernel-abi \
    network-manager kbd alsa-utils tmux default-jre-headless
