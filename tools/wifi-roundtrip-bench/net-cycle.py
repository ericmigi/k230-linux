#!/usr/bin/env python3
"""Time one cold boot of an already halted K230 until its nRF holds a new HTTP result."""
import argparse
import hashlib
import json
import re
import sys
import threading
import time
from pathlib import Path

RESULT = re.compile(r"request_id=(\d+) http_status=(\d+) length=(\d+) body=([0-9a-fA-F]*)")
STAGES = [(b"U-Boot SPL ", "spl"), (b"U-Boot 2022.10", "u_boot"),
          (b"## Booting kernel", "boot_image"), (b"Starting kernel", "kernel_handoff"),
          (b"OpenSBI v", "opensbi"), (b"Linux version ", "linux"),
          (b"login:", "login_prompt")]


def receipt(lines):
    lines = [line.strip() for line in lines if line.strip()]
    if lines == ["no result"]:
        return None
    match = RESULT.fullmatch(lines[0]) if len(lines) == 1 else None
    if not match:
        raise ValueError("unexpected nRF result format")
    rid, status, length = map(int, match.groups()[:3])
    body = bytes.fromhex(match[4])
    if not (rid <= 0xffffffff and 100 <= status <= 599 and len(body) == length <= 192):
        raise ValueError("invalid nRF result fields")
    return {"request_id": rid, "http_status": status, "length": length,
            "body_hex": body.hex(), "sha256": hashlib.sha256(body).hexdigest()}


def capture(port, start, stop, bootargs, report):
    """Record only milestone names. Stop reading entirely at the first login prompt."""
    buf = b""
    stages = report["boot_stages"]
    mode = "interrupt" if bootargs else "listen"
    last_space = 0
    try:
        while not stop.is_set():
            data = port.read(port.in_waiting or 1)
            now = time.monotonic()
            buf = (buf + data)[-8192:]
            at_login = buf.lower().find(b"login:")
            if at_login >= 0:
                buf = buf[:at_login] + b"login:"
            for token, name in STAGES:
                if token in buf and name not in stages:
                    stages[name] = round(now - start, 4)
            if at_login >= 0:
                return
            if mode == "interrupt" and "u_boot" in stages:
                if "boot_image" in stages or "opensbi" in stages:
                    mode = "missed"
                elif b"K230#" in buf:
                    port.write(b"setenv bootargs " + bootargs.encode("ascii") + b"\r")
                    buf, mode = b"", "await_prompt"
                elif now - start - stages["u_boot"] < 1.5 and now - last_space >= .015:
                    port.write(b" ")
                    last_space = now
            elif mode == "await_prompt" and b"K230#" in buf:
                # Always resume the configured normal bootcmd. Never save the environment.
                report["bootargs_sent"] = True
                port.write(b"run bootcmd\r")
                mode = "listen"
    except Exception as exc:
        report["uart_error"] = type(exc).__name__


def cycle(args, report):
    import serial
    from pblconsole import ConsoleLink

    edge = threading.Event()

    class TimedConsole(ConsoleLink):
        def _write(self, data):
            if data == b"k230 power on\r":
                self.power_start = time.monotonic()
                edge.set()
            return super()._write(data)

    link = TimedConsole(args.nrf)
    stop = threading.Event()
    worker = None
    uart = serial.Serial(port=None, baudrate=115200, timeout=.01, write_timeout=1,
                         exclusive=True)
    uart.port = args.uart
    uart.rts = uart.dtr = False
    try:
        uart.open()
        link.open()
        baseline = receipt(link.command("k230 net result", timeout=3))
        stale = baseline["request_id"] if baseline else None
        report["baseline_request_id"] = stale
        if "K230 power: off" not in link.command("k230 power off", timeout=3):
            raise RuntimeError("nRF did not acknowledge power off")
        time.sleep(1)
        uart.reset_input_buffer()
        def capture_from_edge():
            edge.wait()
            if not stop.is_set():
                capture(uart, link.power_start, stop, args.bootargs, report)
        worker = threading.Thread(target=capture_from_edge)
        worker.start()
        if "K230 power: on" not in link.command("k230 power on", timeout=3):
            raise RuntimeError("nRF did not acknowledge power on")
        start = link.power_start
        report["time_origin"] = "host write of nRF k230 power on"
        report["power_on_ack_seconds"] = round(time.monotonic() - start, 4)
        deadline = start + args.timeout
        last_absent = None
        while (left := deadline - time.monotonic()) > 0:
            poll_start = time.monotonic() - start
            current = receipt(link.command("k230 net result", timeout=min(2, left / 2),
                                           ready_timeout=min(1, left / 2)))
            elapsed = time.monotonic() - start
            if current is not None and current["request_id"] != stale:
                report.update(receipt=current, receipt_seconds=round(elapsed, 4),
                              last_absent_poll_start=last_absent)
                return
            last_absent = round(poll_start, 4)
            time.sleep(max(0, min(.10, deadline - time.monotonic())))
        raise TimeoutError("no new nRF request ID before deadline")
    finally:
        stop.set()
        edge.set()
        link.close()
        if worker:
            worker.join(1.5)
        uart.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new JSON receipt file")
    parser.add_argument("--halted", required=True, action="store_true",
                        help="confirm K230 already completed a clean Linux halt")
    parser.add_argument("--nrf", required=True, help="development firmware USB console")
    parser.add_argument("--uart", required=True, help="K230 diagnostic UART")
    parser.add_argument("--bootargs", help="one-shot complete kernel command line via U-Boot")
    parser.add_argument("--timeout", type=float, default=75)
    args = parser.parse_args()
    if args.bootargs is not None and not re.fullmatch(r"[a-zA-Z0-9_.,:=/+@ -]{1,768}", args.bootargs):
        parser.error("bootargs must be plain U-Boot argument text")
    if not 1 <= args.timeout <= 300:
        parser.error("timeout must be 1..300 seconds")
    report = {"boot_stages": {}, "bootargs_requested": bool(args.bootargs), "bootargs_sent": False}
    with args.output.open("x") as output:
        try:
            cycle(args, report)
            ok = (200 <= report["receipt"]["http_status"] < 300 and
                  (not args.bootargs or report["bootargs_sent"]) and
                  "uart_error" not in report and "spl" in report["boot_stages"])
        except Exception as exc:
            report["error"] = str(exc)
            ok = False
        report["ok"] = bool(ok)
        result = json.dumps(report, sort_keys=True)
        print(result, file=output)
        print(result)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
