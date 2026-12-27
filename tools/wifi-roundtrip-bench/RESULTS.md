# Wi-Fi round-trip measurements on Blinix EVT3

The K230 used the bench access point to ping a public server, retrieve a small
HTTPS response, and send it over the board UART to PebbleOS. For every cold
run below, the host read a new request ID and the body directly from the nRF
over USB. The HTTP status, length, and SHA-256 matched Linux, and ICMP
succeeded. Cold times include bootloader, kernel, wireless association,
address configuration, DNS, certificate-verified TLS, and transport.

| Cold configuration | Power-on to readback, seconds |
| --- | --- |
| Debian NetworkManager, IPv4 | 22.74 |
| Start Wi-Fi during init, IPv4 | 14.84, 14.50 |
| Prewarm client and prioritize network, IPv4 | 11.36, 10.53, 10.33 |
| IPv6 autoconfiguration, Python client | 8.13, 7.93, 8.63 |
| Fixed BSSID and earlier router solicitation, experiment | 6.99, 20.19, 6.83 |
| First ready of IPv4 or IPv6, Python client | 8.16, 8.21, 8.66 |
| IPv6, native client | 8.03, 7.26, 7.35 |

The dual-stack test sends a single GET after one address family is ready.
On the bench, IPv6 won all three runs. The IPv4 tests used GitHub's zen
endpoint. The IPv6 and dual-stack tests used httpbingo's UUID endpoint. On
the dual-stack trials radio association was already around five seconds from
the power command, before address configuration or HTTPS. Fixed BSSID and a
shorter initial router-solicitation delay produced both the fastest individual
cold result and a 20.19-second outlier. An earlier native-client prototype
failed to mount its private resolver on the K230 and timed out without a
receipt. The corrected binary uses a regular file in a private mount namespace.

With Linux running and associated, the native IPv6 client completed in
0.337, 0.310, 0.301 seconds. These times run
from client launch on the K230 through transport acknowledgement. The host
then verified the nRF mailbox independently. Idle power was not measured.
The K230 clock was seeded once from the bench host for certificate validation.
The benchmarks used the existing bench SD installation and normal development
firmware. The published factory ZIP matched Git and the local factory SD
image matched its released SHA-256, `cf26c78bf2924714d34d017e9baa949af9efc5c7d97d8df2cce84de434ab036a`.

The [per-run evidence](bench-results.json) contains identifiers, body lengths,
hashes, timing milestones, and ping results. [Bench instructions](README.md)
cover the power cycle and readback.

After removing the test Wi-Fi profile and temporary test account, the K230
booted the guarded compressed kernel, passed all ten on-board self-tests,
and reached the ready gate. The nRF retained the normal development build
and the stock recovery firmware. [Post-test check](post-test-check.txt)
