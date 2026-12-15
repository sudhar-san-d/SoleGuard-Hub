#!/usr/bin/env python3
"""Latency benchmark: p50/p99/max over >= 5000 ALERT->ACK_ALERT events (idle vs stress)."""

from __future__ import annotations

import argparse
import json
import socket
import subprocess
import sys
import time
from pathlib import Path
from typing import Dict, List, Optional

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from sim.echo_stub import EchoHubStub  # noqa: E402
from sim.fleet_sim import (  # noqa: E402
    TYPE_ACK_ALERT,
    TYPE_ALERT,
    Frame,
    FrameDecoder,
    parse_tcp_endpoint,
)


def percentile(sorted_vals: List[float], p: float) -> float:
    if not sorted_vals:
        return 0.0
    idx = int((p / 100.0) * (len(sorted_vals) - 1))
    return sorted_vals[idx]


def measure_latency(endpoint: str, count: int = 5000) -> Dict[str, float]:
    host, port = parse_tcp_endpoint(endpoint)
    latencies_ms: List[float] = []
    decoder = FrameDecoder()

    with socket.create_connection((host, port), timeout=5.0) as sock:
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.settimeout(2.0)
        for seq in range(1, count + 1):
            frame = Frame(device_id=1, seq=seq & 0xFFFF, ftype=TYPE_ALERT, risk=3, battery=90)
            t0 = time.perf_counter_ns()
            sock.sendall(frame.encode())
            acked = False
            while not acked:
                chunk = sock.recv(4096)
                if not chunk:
                    raise RuntimeError("Connection closed during latency benchmark")
                for rx in decoder.feed(chunk):
                    if rx.ftype == TYPE_ACK_ALERT and rx.seq == (seq & 0xFFFF):
                        t1 = time.perf_counter_ns()
                        latencies_ms.append((t1 - t0) / 1e6)
                        acked = True
                        break

    latencies_ms.sort()
    return {
        "count": len(latencies_ms),
        "p50_ms": round(percentile(latencies_ms, 50.0), 4),
        "p99_ms": round(percentile(latencies_ms, 99.0), 4),
        "max_ms": round(latencies_ms[-1] if latencies_ms else 0.0, 4),
    }


def run_benchmark(
    endpoint: Optional[str] = None,
    count: int = 5000,
    stress_bin: Optional[Path] = None,
) -> Dict[str, object]:
    stub: Optional[EchoHubStub] = None
    if endpoint is None:
        stub = EchoHubStub("tcp:127.0.0.1:0")
        port = stub.start()
        endpoint = f"tcp:127.0.0.1:{port}"
        target_mode = "echo_stub"
    else:
        target_mode = "hub"

    try:
        idle = measure_latency(endpoint, count=count)
        stress_proc: Optional[subprocess.Popen[bytes]] = None
        if stress_bin and stress_bin.exists():
            stress_proc = subprocess.Popen(
                [str(stress_bin), "--duration", "30"],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        try:
            under_stress = measure_latency(endpoint, count=count)
        finally:
            if stress_proc is not None:
                stress_proc.terminate()
                stress_proc.wait(timeout=2.0)
        return {
            "status": "OK",
            "target": target_mode,
            "idle": idle,
            "stress": under_stress,
            "stress_bin_used": bool(stress_bin and stress_bin.exists()),
        }
    finally:
        if stub is not None:
            stub.stop()


def main() -> int:
    parser = argparse.ArgumentParser(description="SoleGuard latency benchmark")
    parser.add_argument("--target", help="Hub TCP endpoint (omit to use echo_stub)")
    parser.add_argument("--count", type=int, default=5000, help="Number of events (>= 5000)")
    parser.add_argument("--stress-bin", type=Path, help="Path to compiled stress binary")
    args = parser.parse_args()
    res = run_benchmark(endpoint=args.target, count=args.count, stress_bin=args.stress_bin)
    print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
