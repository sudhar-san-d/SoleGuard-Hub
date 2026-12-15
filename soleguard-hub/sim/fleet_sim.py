#!/usr/bin/env python3
"""SoleGuard Fleet Simulator (Python 3 stdlib only).

Simulates N wearables over TCP (connecting to or listening for hub `tcp:host:port`),
encoding/decoding 12-byte SoleGuard frames with CRC16-CCITT (poly 0x1021, init 0xFFFF),
supporting scenarios from `sim/scenarios/*.json`, and logging `CMD_BUZZ` and `ACK_ALERT`.
"""

from __future__ import annotations

import argparse
import dataclasses
import json
import logging
import random
import socket
import struct
import sys
import threading
import time
from pathlib import Path
from typing import Callable, List, Optional, Tuple

FRAME_SIZE = 12
FRAME_START = 0xA5
FRAME_VERSION = 0x01
FRAME_STRUCT = struct.Struct("<BBHHBBBBH")

# Frame types
TYPE_HEARTBEAT = 0x01
TYPE_ALERT = 0x02
TYPE_FAULT = 0x03
TYPE_REVIEW = 0x04

TYPE_ACK_ALERT = 0x10
TYPE_CMD_BUZZ = 0x20
TYPE_CMD_LED = 0x21
TYPE_BRIDGE_BTN_ACK = 0x22
TYPE_BRIDGE_HELLO = 0x23

TYPE_NAMES = {
    TYPE_HEARTBEAT: "HEARTBEAT",
    TYPE_ALERT: "ALERT",
    TYPE_FAULT: "FAULT",
    TYPE_REVIEW: "REVIEW",
    TYPE_ACK_ALERT: "ACK_ALERT",
    TYPE_CMD_BUZZ: "CMD_BUZZ",
    TYPE_CMD_LED: "CMD_LED",
    TYPE_BRIDGE_BTN_ACK: "BRIDGE_BTN_ACK",
    TYPE_BRIDGE_HELLO: "BRIDGE_HELLO",
}

LOG = logging.getLogger("fleet_sim")


def crc16_ccitt(data: bytes) -> int:
    """Compute CRC16-CCITT (poly 0x1021, init 0xFFFF) over `data`."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


@dataclasses.dataclass
class Frame:
    device_id: int
    seq: int
    ftype: int
    risk: int = 0
    battery: int = 100
    flags: int = 0
    version: int = FRAME_VERSION

    def encode(self) -> bytes:
        body = struct.pack(
            "<BHHBBBB",
            self.version & 0xFF,
            self.device_id & 0xFFFF,
            self.seq & 0xFFFF,
            self.ftype & 0xFF,
            self.risk & 0xFF,
            self.battery & 0xFF,
            self.flags & 0xFF,
        )
        crc = crc16_ccitt(body)
        return bytes([FRAME_START]) + body + struct.pack("<H", crc)

    @classmethod
    def decode(cls, raw: bytes) -> Optional["Frame"]:
        if len(raw) != FRAME_SIZE:
            return None
        start, version, dev_id, seq, ftype, risk, batt, flags, crc = FRAME_STRUCT.unpack(raw)
        if start != FRAME_START or version != FRAME_VERSION:
            return None
        if crc16_ccitt(raw[1:10]) != crc:
            return None
        return cls(
            device_id=dev_id,
            seq=seq,
            ftype=ftype,
            risk=risk,
            battery=batt,
            flags=flags,
            version=version,
        )


class FrameDecoder:
    """Streaming byte-by-byte resynchronizing decoder for 12-byte SoleGuard frames."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self.crc_errors = 0
        self.resync_skips = 0

    def feed(self, data: bytes) -> List[Frame]:
        self._buf.extend(data)
        frames: List[Frame] = []
        while len(self._buf) >= FRAME_SIZE:
            if self._buf[0] != FRAME_START or self._buf[1] != FRAME_VERSION:
                del self._buf[0]
                self.resync_skips += 1
                continue
            candidate = bytes(self._buf[:FRAME_SIZE])
            frame = Frame.decode(candidate)
            if frame is None:
                # CRC failed; advance 1 byte and continue scanning
                del self._buf[0]
                self.crc_errors += 1
                continue
            del self._buf[:FRAME_SIZE]
            frames.append(frame)
        return frames


def parse_tcp_endpoint(spec: str) -> Tuple[str, int]:
    """Parse `tcp:host:port` or `host:port`."""
    s = spec.strip()
    if s.startswith("tcp:"):
        s = s[4:]
    host, port_str = s.rsplit(":", 1)
    return host or "127.0.0.1", int(port_str)


def load_scenario(path: Path) -> dict:
    with path.open("r", encoding="utf-8") as fh:
        return json.load(fh)


class FleetSimulator:
    """Simulates N wearables over a TCP link according to a scenario dict."""

    def __init__(
        self,
        endpoint: str,
        listen: bool = False,
        scenario: Optional[dict] = None,
        rng_seed: int = 42,
        on_rx_frame: Optional[Callable[[Frame], None]] = None,
    ) -> None:
        self.host, self.port = parse_tcp_endpoint(endpoint)
        self.listen = listen
        self.scenario = scenario or {}
        self.rng = random.Random(rng_seed)
        self.on_rx_frame = on_rx_frame

        self.device_count: int = int(self.scenario.get("device_count", 4))
        self.duration_s: float = float(self.scenario.get("duration_s", 5.0))
        self.interval_ms: float = float(self.scenario.get("interval_ms", 250.0))
        self.alert_prob: float = float(self.scenario.get("alert_prob", 0.1))
        self.drop_prob: float = float(self.scenario.get("drop_prob", 0.0))
        self.corrupt_prob: float = float(self.scenario.get("corrupt_prob", 0.0))
        self.silent_devices: set[int] = set(self.scenario.get("silent_devices", []))
        self.burst_size: int = int(self.scenario.get("burst_size", 1))

        self.tx_count = 0
        self.rx_count = 0
        self.ack_alert_count = 0
        self.cmd_buzz_count = 0
        self.rx_frames: List[Frame] = []
        self._stop = threading.Event()

    def _connect(self, timeout_s: float = 5.0) -> socket.socket:
        if self.listen:
            srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            srv.settimeout(timeout_s)
            srv.bind((self.host, self.port))
            srv.listen(1)
            try:
                conn, _ = srv.accept()
                conn.settimeout(0.2)
                return conn
            finally:
                srv.close()
        sock = socket.create_connection((self.host, self.port), timeout=timeout_s)
        sock.settimeout(0.2)
        return sock

    def _rx_loop(self, sock: socket.socket) -> None:
        decoder = FrameDecoder()
        while not self._stop.is_set():
            try:
                chunk = sock.recv(4096)
                if not chunk:
                    break
                for frame in decoder.feed(chunk):
                    self.rx_count += 1
                    self.rx_frames.append(frame)
                    if frame.ftype == TYPE_ACK_ALERT:
                        self.ack_alert_count += 1
                        LOG.info("RX ACK_ALERT dev=%d seq=%d", frame.device_id, frame.seq)
                    elif frame.ftype == TYPE_CMD_BUZZ:
                        self.cmd_buzz_count += 1
                        LOG.info("RX CMD_BUZZ dev=%d level=%d", frame.device_id, frame.risk)
                    if self.on_rx_frame:
                        self.on_rx_frame(frame)
            except socket.timeout:
                continue
            except OSError:
                break

    def run(self) -> dict:
        self._stop.clear()
        sock = self._connect()
        rx_thread = threading.Thread(target=self._rx_loop, args=(sock,), daemon=True)
        rx_thread.start()

        seqs = {dev_id: 1 for dev_id in range(1, self.device_count + 1)}
        start = time.monotonic()
        try:
            while not self._stop.is_set() and (time.monotonic() - start) < self.duration_s:
                for dev_id in range(1, self.device_count + 1):
                    if dev_id in self.silent_devices:
                        continue
                    for _ in range(self.burst_size):
                        is_alert = self.rng.random() < self.alert_prob
                        ftype = TYPE_ALERT if is_alert else TYPE_HEARTBEAT
                        risk = 3 if is_alert else 0
                        frame = Frame(
                            device_id=dev_id,
                            seq=seqs[dev_id],
                            ftype=ftype,
                            risk=risk,
                            battery=max(10, 100 - (seqs[dev_id] % 90)),
                            flags=0,
                        )
                        seqs[dev_id] = (seqs[dev_id] + 1) & 0xFFFF
                        if self.rng.random() < self.drop_prob:
                            continue
                        raw = bytearray(frame.encode())
                        if self.rng.random() < self.corrupt_prob:
                            raw[-1] ^= 0xFF
                        sock.sendall(bytes(raw))
                        self.tx_count += 1
                time.sleep(self.interval_ms / 1000.0)
        finally:
            time.sleep(0.1)
            self._stop.set()
            try:
                sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            sock.close()
            rx_thread.join(timeout=1.0)

        return {
            "tx_count": self.tx_count,
            "rx_count": self.rx_count,
            "ack_alert_count": self.ack_alert_count,
            "cmd_buzz_count": self.cmd_buzz_count,
        }


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="SoleGuard wearable fleet simulator")
    parser.add_argument("--target", default="tcp:127.0.0.1:9000", help="Hub TCP endpoint (tcp:host:port)")
    parser.add_argument("--listen", action="store_true", help="Listen for hub connection instead of connecting")
    parser.add_argument("--scenario", type=Path, help="Path to scenario JSON file")
    parser.add_argument("--devices", type=int, help="Override device count")
    parser.add_argument("--duration", type=float, help="Override duration in seconds")
    parser.add_argument("-v", "--verbose", action="store_true", help="Verbose logging")
    args = parser.parse_args(argv)

    logging.basicConfig(
        level=logging.INFO if args.verbose else logging.WARNING,
        format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
    )

    scenario = load_scenario(args.scenario) if args.scenario else {}
    if args.devices is not None:
        scenario["device_count"] = args.devices
    if args.duration is not None:
        scenario["duration_s"] = args.duration

    sim = FleetSimulator(args.target, listen=args.listen, scenario=scenario)
    stats = sim.run()
    print(json.dumps(stats))
    return 0


if __name__ == "__main__":
    sys.exit(main())
