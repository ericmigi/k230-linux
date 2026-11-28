# Cyberdeck power-on to PebbleOS receipt

This bench procedure measures a cold K230. The nRF remains on throughout. The
host starts a monotonic stopwatch when it writes the USB power-on command and
stops it after the nRF returns a new request ID and the exact HTTP body. The
previous ID is sampled before rail-off. UART boot milestones are recorded
separately without capturing login text.

Use the normal development firmware from branch `codex/blinix-net-normal-dev`
and the native UART add-on from `bench/fast-boot-input`. Install the
[Wi-Fi profile](profiles/README.md) on the test card. Install the two systemd
unit files in this directory into `/etc/systemd/system` and the executable
`network-bench-continue` into `/usr/local/sbin`. Run `systemctl daemon-reload`.
The test target starts the UART service first, then starts the full Debian
graph after the request, with a bounded fallback if fetching fails. Use an
accurate UTC clock for HTTPS. The bench card was seeded once from the host.

## Reproduce one cycle

1. Shut Linux down cleanly and wait for its kernel to report power down.
2. From mfgtools' Python environment, run the command below. Supply the
   development firmware's USB console and the K230's diagnostic UART. Pass
   the complete working kernel command line, appending the desired profile
   and `systemd.unit=network-bench.target`. The override lasts for one boot.
3. Save the profile's `fetch.jsonl` as `cycle-linux.txt` alongside `cycle.json`.
   Verify the match with `python3 verify-cold-evidence.py cycle.json`.
   The check requires HTTP 200, matching ID, length, and SHA-256 across
   Linux and PebbleOS, and a successful ICMP echo.

```sh
python net-cycle.py --halted --nrf "$NRF_USB" --uart "$K230_UART" \
  --bootargs "$BOOTARGS init=/usr/local/sbin/blinix-nettrial-v6-init systemd.unit=network-bench.target" cycle.json
```

The local factory ZIP and its firmware can be checked independently against
the hardware-files repository. All test programs in this directory are
installed manually on the bench.
