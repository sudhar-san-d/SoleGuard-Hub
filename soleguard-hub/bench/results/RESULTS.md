# SoleGuard Benchmark Results

## 1. Latency (`bench/latency.py`, >= 5000 events)
- Target: `echo_stub`
- Stress generator: `echo_stub baseline (stress binary not built)`

| Mode | Events | p50 (ms) | p99 (ms) | max (ms) |
|------|--------|----------|----------|----------|
| Idle | 5000 | 0.1204 | 0.6688 | 1.7794 |
| Stress | 5000 | 0.1214 | 0.4887 | 2.5242 |

## 2. Kill/Restart Recovery (`bench/killtest.py`)
- Status: **NOT RUN** (host C binaries not built (D:\Sudharsan_Engineering\Projects\w3-sim-bench\soleguard-hub\build\alertd missing))

## 3. Powercut Resilience (`bench/powercut.py`)
- Status: **NOT RUN** (host C binaries not built (D:\Sudharsan_Engineering\Projects\w3-sim-bench\soleguard-hub\build\alertd missing))
