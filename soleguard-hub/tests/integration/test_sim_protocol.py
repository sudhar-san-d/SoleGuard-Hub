#!/usr/bin/env python3
"""Integration tests for fleet_sim.py against echo_stub.py."""

from __future__ import annotations

import socket
import sys
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from sim.echo_stub import EchoHubStub  # noqa: E402
from sim.fleet_sim import (  # noqa: E402
    TYPE_ACK_ALERT,
    TYPE_ALERT,
    TYPE_CMD_BUZZ,
    TYPE_HEARTBEAT,
    FleetSimulator,
    Frame,
    FrameDecoder,
)


class TestSimProtocol(unittest.TestCase):
    def setUp(self) -> None:
        self.stub = EchoHubStub("tcp:127.0.0.1:0")
        self.port = self.stub.start()

    def tearDown(self) -> None:
        self.stub.stop()

    def _wait_for_frames(self, expected_count: int, timeout_s: float = 2.0) -> None:
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            if len(self.stub.rx_frames) >= expected_count:
                return
            time.sleep(0.02)

    def test_good_frames(self) -> None:
        f1 = Frame(device_id=1, seq=1, ftype=TYPE_HEARTBEAT, risk=0, battery=95)
        f2 = Frame(device_id=2, seq=7, ftype=TYPE_HEARTBEAT, risk=1, battery=80)
        with socket.create_connection(("127.0.0.1", self.port), timeout=2.0) as sock:
            sock.sendall(f1.encode() + f2.encode())
            self._wait_for_frames(2)
        self.assertEqual(len(self.stub.rx_frames), 2)
        self.assertEqual(self.stub.rx_frames[0].device_id, 1)
        self.assertEqual(self.stub.rx_frames[1].device_id, 2)
        self.assertEqual(self.stub.decoder.crc_errors, 0)

    def test_bad_crc_resync(self) -> None:
        bad = bytearray(Frame(device_id=1, seq=1, ftype=TYPE_HEARTBEAT).encode())
        bad[-1] ^= 0xFF
        good = Frame(device_id=3, seq=9, ftype=TYPE_HEARTBEAT).encode()
        with socket.create_connection(("127.0.0.1", self.port), timeout=2.0) as sock:
            sock.sendall(bytes(bad) + good)
            self._wait_for_frames(1)
        self.assertEqual(len(self.stub.rx_frames), 1)
        self.assertEqual(self.stub.rx_frames[0].device_id, 3)
        self.assertGreaterEqual(self.stub.decoder.crc_errors, 1)

    def test_truncated_frames(self) -> None:
        raw = Frame(device_id=4, seq=12, ftype=TYPE_HEARTBEAT).encode()
        with socket.create_connection(("127.0.0.1", self.port), timeout=2.0) as sock:
            sock.sendall(raw[:5])
            time.sleep(0.05)
            self.assertEqual(len(self.stub.rx_frames), 0)
            sock.sendall(raw[5:])
            self._wait_for_frames(1)
        self.assertEqual(len(self.stub.rx_frames), 1)
        self.assertEqual(self.stub.rx_frames[0].device_id, 4)
        self.assertEqual(self.stub.rx_frames[0].seq, 12)

    def test_gapped_frames(self) -> None:
        good1 = Frame(device_id=5, seq=1, ftype=TYPE_HEARTBEAT).encode()
        gap = b"\x00\xFF\xA5\x02\x99\x88"
        good2 = Frame(device_id=5, seq=2, ftype=TYPE_HEARTBEAT).encode()
        with socket.create_connection(("127.0.0.1", self.port), timeout=2.0) as sock:
            sock.sendall(good1 + gap + good2)
            self._wait_for_frames(2)
        self.assertEqual(len(self.stub.rx_frames), 2)
        self.assertEqual([f.seq for f in self.stub.rx_frames], [1, 2])
        self.assertGreaterEqual(self.stub.decoder.resync_skips, len(gap))

    def test_alert_ack_roundtrip(self) -> None:
        scenario = {
            "device_count": 2,
            "duration_s": 0.4,
            "interval_ms": 100,
            "alert_prob": 1.0,
            "drop_prob": 0.0,
            "corrupt_prob": 0.0,
            "silent_devices": [],
            "burst_size": 1,
        }
        sim = FleetSimulator(f"tcp:127.0.0.1:{self.port}", scenario=scenario)
        stats = sim.run()
        self.assertGreater(stats["tx_count"], 0)
        self.assertEqual(stats["ack_alert_count"], stats["tx_count"])
        self.assertEqual(stats["cmd_buzz_count"], stats["tx_count"])
        rx_types = {f.ftype for f in sim.rx_frames}
        self.assertIn(TYPE_ACK_ALERT, rx_types)
        self.assertIn(TYPE_CMD_BUZZ, rx_types)


if __name__ == "__main__":
    unittest.main()
