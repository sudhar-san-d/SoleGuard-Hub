#!/usr/bin/env python3
"""Tiny echo / fake-hub TCP stub for standalone testing of fleet_sim.py."""

from __future__ import annotations

import argparse
import socket
import sys
import threading
from typing import Optional

from sim.fleet_sim import (
    TYPE_ACK_ALERT,
    TYPE_ALERT,
    TYPE_CMD_BUZZ,
    Frame,
    FrameDecoder,
    parse_tcp_endpoint,
)


class EchoHubStub:
    """Fake hub TCP server that decodes SoleGuard frames and responds to ALERTs."""

    def __init__(self, endpoint: str = "tcp:127.0.0.1:0") -> None:
        self.host, self.port = parse_tcp_endpoint(endpoint)
        self._srv: Optional[socket.socket] = None
        self._stop = threading.Event()
        self._thread: Optional[threading.Thread] = None
        self.decoder = FrameDecoder()
        self.rx_frames: list[Frame] = []

    def start(self) -> int:
        self._srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._srv.bind((self.host, self.port))
        self._srv.listen(4)
        self._srv.settimeout(0.2)
        self.port = self._srv.getsockname()[1]
        self._stop.clear()
        self._thread = threading.Thread(target=self._accept_loop, daemon=True)
        self._thread.start()
        return self.port

    def _accept_loop(self) -> None:
        assert self._srv is not None
        while not self._stop.is_set():
            try:
                conn, _ = self._srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            t = threading.Thread(target=self._handle_client, args=(conn,), daemon=True)
            t.start()

    def _handle_client(self, conn: socket.socket) -> None:
        conn.settimeout(0.2)
        try:
            while not self._stop.is_set():
                try:
                    data = conn.recv(4096)
                    if not data:
                        break
                    for frame in self.decoder.feed(data):
                        self.rx_frames.append(frame)
                        if frame.ftype == TYPE_ALERT:
                            ack = Frame(
                                device_id=frame.device_id,
                                seq=frame.seq,
                                ftype=TYPE_ACK_ALERT,
                                risk=0,
                                battery=frame.battery,
                                flags=0,
                            )
                            buzz = Frame(
                                device_id=frame.device_id,
                                seq=frame.seq,
                                ftype=TYPE_CMD_BUZZ,
                                risk=1,
                                battery=0,
                                flags=0,
                            )
                            conn.sendall(ack.encode() + buzz.encode())
                except socket.timeout:
                    continue
                except OSError:
                    break
        finally:
            conn.close()

    def stop(self) -> None:
        self._stop.set()
        if self._srv is not None:
            try:
                self._srv.close()
            except OSError:
                pass
        if self._thread is not None:
            self._thread.join(timeout=1.0)


def main() -> int:
    parser = argparse.ArgumentParser(description="SoleGuard echo/fake-hub stub")
    parser.add_argument("--listen", default="tcp:127.0.0.1:9000", help="Listen endpoint")
    args = parser.parse_args()
    stub = EchoHubStub(args.listen)
    port = stub.start()
    print(f"EchoHubStub listening on {stub.host}:{port}", flush=True)
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        stub.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
