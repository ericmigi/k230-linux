#!/bin/sh
# Test cyberdeck-watch-status on a made-up root. Needs Linux.
set -eu
r=$(mktemp -d); trap 'rm -rf "$r"' EXIT
here=$(dirname "$0")
z=/usr/share/zoneinfo
mkdir -p "$r/run/cyberdeck-service" "$r/run/systemd/timesync" "$r/etc" "$r$z/Europe"
printf TZif2 > "$r$z/Europe/Paris"; printf TZif2 > "$r/secret"; echo text > "$r$z/zonetab"
run() { printf "$1" > "$r/run/cyberdeck-service/watch-status"; ln -sfn $z/Etc/UTC "$r/etc/localtime"; out=$("$here/cyberdeck-watch-status" "$r"); }
zone_is() { [ "$(readlink "$r/etc/localtime")" = "$1" ] || { echo "FAIL $2"; exit 1; }; }
quiet() { [ -z "$out" ] || { echo "FAIL $1: $out"; exit 1; }; }
run 'TIMEZONE=Europe/Paris\n'; zone_is $z/Europe/Paris known
for bad in UTC-4 ../../../secret /secret Europe//Paris ./Europe/Paris Europe/ zonetab; do
    run "TIMEZONE=$bad\n"; zone_is $z/Etc/UTC "$bad"
done
run 'BATTERY=80\n'; zone_is $z/Etc/UTC absent
read -r up _ < /proc/uptime; booted=$(($(date +%s) - ${up%.*}))
run "BOOTED_AT=$booted\n"; quiet 'right clock'
run "BOOTED_AT=$((booted - 200))\n"; quiet 'slow watch'
run "BOOTED_AT=$((booted + 5000))\n"
want=$(($(date +%s) + 5000)); got=${out#date -s @}
[ $((want - got)) -ge -2 ] && [ $((want - got)) -le 2 ] || { echo "FAIL clock: $out, not $want"; exit 1; }
f=/usr/share/consolefonts; mkdir -p "$r$f" "$r/etc/cyberdeck"; touch "$r$f/blinix-8x13.psf"
echo 'root:x:0:0::/root:/bin/bash' > "$r/etc/passwd"; echo /bin/bash > "$r/etc/shells"
echo 'svc:x:1000:1000::/:/usr/sbin/nologin' >> "$r/etc/passwd"
run 'TEXT_SIZE=2\n'; [ "$out" = "setfont -C /dev/tty1 $f/blinix-8x13.psf" ] || { echo "FAIL font: $out"; exit 1; }
for same in 'TEXT_SIZE=2\n' 'TEXT_SIZE=9\n' 'AUTO_SIGN_IN=0\n'; do run "$same"; quiet "$same"; done
first() { [ "$(echo "$out" | head -n 1)" = "$1" ] || { echo "FAIL $1: $out"; exit 1; }; }
run 'AUTO_SIGN_IN=1\n'; first 'autologin on root'
run 'AUTO_SIGN_IN=1\n'; quiet 'same sign-in'
run 'AUTO_SIGN_IN=0\n'; first 'autologin off'
echo 'ann:x:1001:1001::/home/ann:/bin/bash' >> "$r/etc/passwd"
run 'AUTO_SIGN_IN=1\n'; first 'autologin on ann'
: > "$r/etc/cyberdeck/watch-auto-sign-in"; run 'AUTO_SIGN_IN=0\n'; quiet 'empty after a power cut'
touch "$r/run/systemd/timesync/synchronized"
run "BOOTED_AT=$((booted + 5000))\n"; quiet synchronized
echo ok
