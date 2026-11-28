"""Host-side race and replay regressions for the generated dual-stack client."""
import http.client
import socket
import unittest
from types import ModuleType
from unittest.mock import MagicMock, patch
from urllib.parse import urlsplit

from build import SOURCE, render


client = ModuleType("dual_client")
exec(compile(render((SOURCE / "fetch.py.in").read_text(), "dual"), "dual-fetch", "exec"), client.__dict__)


class DualTests(unittest.TestCase):
    def test_ready_ipv4_wins_without_touching_the_ipv6_resolver(self):
        with (patch.object(socket, "if_nametoindex", return_value=3),
              patch.object(client, "try_ipv4", return_value="192.0.2.2"),
              patch.object(client, "global_source") as ipv6,
              patch.object(client, "report")):
            self.assertEqual(client.wait_stack("wlan0", client.time.monotonic() + 1, None),
                             (socket.AF_INET, "192.0.2.2"))
            ipv6.assert_not_called()

    def test_ipv6_source_must_have_completed_dad_and_be_preferred(self):
        rows = [f"2606{index:028x} 03 40 00 {flag:02x} wlan0\n"
                for index, flag in enumerate([0x40, 0x08, 0x20, 0x04, 0])]
        with patch("builtins.open", unittest.mock.mock_open(read_data="".join(rows))):
            self.assertEqual(client.global_source("wlan0"), "2606::4")

    def test_ambiguous_http_failure_does_not_enter_the_connect_retry_path(self):
        context = MagicMock()
        with (patch.object(socket, "getaddrinfo", return_value=[
                  (socket.AF_INET, socket.SOCK_STREAM, 0, "", ("192.0.2.5", 443))]),
              patch.object(socket, "socket"), patch.object(socket, "SO_BINDTODEVICE", 25, create=True),
              patch.object(client, "report"), patch.object(http.client, "HTTPSConnection") as https):
            conn = https.return_value
            conn.getresponse.side_effect = http.client.RemoteDisconnected("peer closed")
            with self.assertRaisesRegex(RuntimeError, "after transmission began"):
                client.fetch(urlsplit("https://example.test/result"), "wlan0", 1, context,
                             "192.0.2.2", socket.AF_INET)
            conn.request.assert_called_once()


if __name__ == "__main__":
    unittest.main()
