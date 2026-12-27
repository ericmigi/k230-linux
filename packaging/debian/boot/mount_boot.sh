#!/bin/bash
# The base image's script, changed to grow the root partition on the first boot only.
# Delete the stamp to grow it again, e.g. after copying the card to a larger one.
bootddev=$(cat /proc/cmdline  | sed  -n  "s#root=\(\/dev\/mmcblk[0-9]\).*#\1#p" )
resized=/var/lib/mount_boot.resized
if [ ! -e "$resized" ]; then
    echo -e "Fix\n" | parted ---pretend-input-tty ${bootddev} print
    sd_size=$(parted ${bootddev} print | grep ${bootddev} | cut -d: -f2)
    # Stamp only when both steps worked, so a failed grow is retried on the next boot.
    parted ${bootddev} resizepart 2 ${sd_size} && resize2fs ${bootddev}p2 && touch "$resized"
fi
mount ${bootddev}p1 /boot
[ -f /etc/fw_env.config ] || echo "${bootddev}   0x300000 0x2000" >/etc/fw_env.config
