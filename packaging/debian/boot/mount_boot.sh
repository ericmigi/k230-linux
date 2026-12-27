#!/bin/bash
# The base image's script, changed to grow the root partition on the first boot only.
# /boot is mounted by boot.automount.
# Delete the stamp to grow it again, e.g. after copying the card to a larger one.
bootddev=$(cat /proc/cmdline  | sed  -n  "s#root=\(\/dev\/mmcblk[0-9]\).*#\1#p" )
# Before the stamp: with the stamp in place this script no longer runs.
[ -f /etc/fw_env.config ] || echo "${bootddev}   0x300000 0x2000" >/etc/fw_env.config
resized=/var/lib/mount_boot.resized
if [ ! -e "$resized" ]; then
    echo -e "Fix\n" | parted ---pretend-input-tty ${bootddev} print
    # The root partition is mounted, so parted asks for confirmation; -s would refuse.
    printf 'Yes\n' | parted ---pretend-input-tty ${bootddev} resizepart 2 100%
    # Stamp when the partition reaches the end of the card (less than 2 MiB left),
    # else try again on the next boot.
    d=${bootddev#/dev/}
    left=$(( $(cat /sys/block/$d/size) - $(cat /sys/block/$d/${d}p2/start) - $(cat /sys/block/$d/${d}p2/size) ))
    resize2fs ${bootddev}p2 && [ "$left" -lt 4096 ] && touch "$resized"
fi
