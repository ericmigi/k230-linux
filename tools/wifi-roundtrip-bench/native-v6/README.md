# Native IPv6 HTTPS fetch for the Blinix bench

This optional backend runs the IPv6 round-trip profile without starting Python
on the K230. It waits for a preferred global IPv6 address and default route on
`wlan0`, then starts an ICMPv6 ping and an HTTPS GET to
`https://httpbingo.org/uuid`. It leaves duplicate-address detection enabled.
A private mount namespace gives the fetch and ping processes the bench resolver
`2606:4700:4700::1111`.

## Build

On a Debian trixie RISC-V development system with `gcc`, `libc6-dev`,
`libcurl4-openssl-dev` and `libssl-dev` installed, run from this directory:

```sh
cc -Os -s -Wall -Wextra -Werror fetch.c -lcurl -lcrypto -o blinix-nettrial-v6-fetch
```

For cross-compilation, use `riscv64-linux-gnu-gcc` with the same flags and a
Debian riscv64 sysroot containing those development packages. The executable
dynamically links to `libcurl.so.4`, `libcrypto.so.3` and `libc.so.6`. The bench
card also needs its normal CA bundle, `/usr/bin/ping` and the native UART
daemon providing `/run/cyberdeck-service/net-result.sock`.

## Run

The IPv6 bench worker invokes `/usr/local/sbin/blinix-nettrial-v6-fetch` as
root. To test this backend, preserve the existing fetch program and install
the newly built executable at that path with mode 0755. Run the existing
round-trip profile, or invoke the program directly on a connected bench:

```sh
/usr/local/sbin/blinix-nettrial-v6-fetch https://httpbingo.org/uuid --interface wlan0 --timeout 60
```

The program emits JSON Lines to stdout. It verifies the TLS certificate and
hostname, requires HTTP 200 and accepts 1–192 response bytes. A matching
acknowledgement from the local root-owned transport endpoint produces the
`transport_ack` event. The host verifier independently checks the request ID and
body digest from PebbleOS. A successful exit also requires a successful ping.

The measured RISC-V executable had SHA-256
`f8722e4ea406772be94275992307ff6642a69104aa35c2c3c58633bb009d8733`.
Rebuilding the formatted source with Debian's GCC 14.2.0 cross-compiler and
the bench image's curl and crypto libraries reproduced that hash.
