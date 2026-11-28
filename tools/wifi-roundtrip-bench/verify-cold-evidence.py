"""Compare a hardware power-cycle receipt to the Linux result and ping log."""
import argparse
import hashlib
import json
from pathlib import Path


def verify(path):
    host = json.loads(path.read_text())
    notes = path.with_name(path.stem + "-linux.txt").read_text().splitlines()
    events = (json.loads(line) for line in notes if line.startswith("{"))
    phases = {event["event"]: event for event in events}
    receipt = host["receipt"]
    response = phases["https_reply"]
    body = bytes.fromhex(receipt["body_hex"])
    digest = hashlib.sha256(body).hexdigest()
    checks = {
        "cold boot": host["ok"],
        "fresh ID": receipt["request_id"] != host["baseline_request_id"],
        "matching ID": receipt["request_id"] == response["request_id"] == phases["transport_ack"]["request_id"],
        "HTTP success": receipt["http_status"] == response["status"] == 200,
        "body length": 0 < len(body) == receipt["length"] == response["length"] <= 192,
        "body digest": receipt["sha256"] == response["sha256"] == digest,
        "ICMP echo": phases["icmp"]["success"],
    }
    failures = [name for name, ok in checks.items() if not ok]
    if failures:
        raise ValueError(f"{path}: failed {', '.join(failures)}")
    print(path.stem, host["receipt_seconds"], receipt["request_id"], len(body), digest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", type=Path, nargs="+")
    for filename in parser.parse_args().runs:
        verify(filename)
