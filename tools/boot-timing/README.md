# One-boot Blinix terminal timing experiments

The display-only experiment starts the packaged Sharp module in parallel with Debian PID 1. Install `cyberdeck-display-init` under `/usr/local/sbin/` and add `init=/usr/local/sbin/cyberdeck-display-init` to one boot's kernel arguments.

## Local terminal lower bound

This profile measures cold power to a working Linux console on the Blinix LCD. During the measurement, tty1 runs Debian's installed agetty and login with the card's normal PAM and account databases. The native keyboard service owns ttyS2 and uinput. Networking, SSH, logind, regular system services, other gettys and factory checks start after handover. The optional bench observer reads tty1 and writes timing markers to ttyS0.

Cross-compile the supervisor on Linux:

```sh
riscv64-linux-gnu-gcc -std=gnu11 -Os -Wall -Wextra -Werror -static -s terminal-init.c -o blinix-terminal-init
```

Install the two files on the bench card as root:

```sh
install -D -m 0755 blinix-terminal-init /usr/local/sbin/blinix-terminal-init
install -D -m 0644 terminal-policy.sha256 /usr/local/share/blinix-terminal-policy.sha256
sha256sum --strict -c /usr/local/share/blinix-terminal-policy.sha256
test -x /usr/local/libexec/cyberdeck_daemon-bench
```

Append `init=/usr/local/sbin/blinix-terminal-init` to the existing kernel arguments for one boot. Omit `systemd.unit=` so the distribution starts its default target after the experiment. Use the existing native-UART build of the keyboard daemon at the path above.

The policy manifest identifies the packaged local-only fstab, NSS configuration and login policy from the factory image. Keep its original digests. A different policy requires review. The experiment declines to start on a mismatch or when either nologin file exists. Username, password and account expiry checks use Debian's login/PAM path.

Log in on tty1 and run `exit` to enter normal Debian. An authenticated root can also run `kill -USR1 1`. The supervisor also hands over when getty exits, the keyboard daemon exits, device bring-up exceeds five seconds, the idle login prompt times out after 35 seconds, or the experiment reaches its 90-second wall-time cap. That cap also ends an active session. At handover the supervisor sends SIGTERM, allows up to one second for cleanup, drains remaining tasks through cgroup v2, and execs stock init as PID 1. The normal systemd units then acquire the display, UART and tty.
