# Sending an HTTPS result to PebbleOS

The Debian image installs `/usr/local/libexec/cyberdeck-net-fetch` and enables
`cyberdeck-net-fetch.service`. Boot skips the unit until
`/etc/cyberdeck/net-fetch.conf` exists. Connect Wi-Fi using NetworkManager and
enable the native UART package version 0.1+native.3-1 or later with its
net-result socket.

For a single request, run as root:

```sh
/usr/local/libexec/cyberdeck-net-fetch https://your-server.example/status --interface wlan0 --timeout 60
```

To select the endpoint at boot, create `/etc/cyberdeck/net-fetch.conf` with
`CYBERDECK_FETCH_URL=https://your-server.example/status` and run
`systemctl start cyberdeck-net-fetch.service` to test it immediately.
Removing the file disables future automatic requests.

The client waits for an IPv4 address, measures one ICMP echo independently of
the TLS connection and binds the TCP connection to the selected interface.
Debian's CA store validates the server certificate and hostname. Use an endpoint
returning at most 192 bytes without content encoding. Final HTTP status and raw
body are delivered together, including error responses. Redirects are reported
as responses. Logs include boot-relative timestamps, the random request ID,
status, body length and SHA-256. `transport_ack` records the nRF transport ACK.
Compare the same request ID, status and body using `k230 net result` on PebbleOS.
