#!/usr/bin/env python3
"""Generates bench/results/RESULTS.md from latency, killtest, and powercut benchmarks."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from bench.killtest import run_killtest  # noqa: E402
from bench.latency import run_benchmark  # noqa: E402
from bench.powercut import run_powercut  # noqa: E402


def generate_report(bin_dir: Path, out_path: Path, count: int = 5000) -> None:
    stress_bin = ROOT / "qnx" / "stress" / "stress"
    lat = run_benchmark(endpoint=None, count=count, stress_bin=stress_bin)
    kill = run_killtest(bin_dir)
    pwr = run_powercut(bin_dir)

    idle = lat["idle"]
    stress = lat["stress"]
    stress_note = "qnx/stress/stress" if lat["stress_bin_used"] else "echo_stub baseline (stress binary not built)"

    lines = [
        "# SoleGuard Benchmark Results",
        "",
        "## 1. Latency (`bench/latency.py`, >= 5000 events)",
        f"- Target: `{lat['target']}`",
        f"- Stress generator: `{stress_note}`",
        "",
        "| Mode | Events | p50 (ms) | p99 (ms) | max (ms) |",
        "|------|--------|----------|----------|----------|",
        f"| Idle | {idle['count']} | {idle['p50_ms']} | {idle['p99_ms']} | {idle['max_ms']} |",
        f"| Stress | {stress['count']} | {stress['p50_ms']} | {stress['p99_ms']} | {stress['max_ms']} |",
        "",
        "## 2. Kill/Restart Recovery (`bench/killtest.py`)",
        f"- Status: **{kill['status']}** ({kill['reason']})",
        "",
        "## 3. Powercut Resilience (`bench/powercut.py`)",
        f"- Status: **{pwr['status']}** ({pwr['reason']})",
        "",
    ]

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate SoleGuard benchmark RESULTS.md")
    parser.add_argument("--bin-dir", type=Path, default=ROOT / "build", help="Hub binary directory")
    parser.add_argument("--out", type=Path, default=ROOT / "bench" / "results" / "RESULTS.md", help="Output markdown path")
    parser.add_argument("--count", type=int, default=5000, help="Latency event count")
    args = parser.parse_args()
    generate_report(args.bin_dir, args.out, count=args.count)
    print(f"Wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
