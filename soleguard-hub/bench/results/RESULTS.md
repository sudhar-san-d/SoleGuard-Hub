# SoleGuard Benchmark Results

## 1. Latency (`bench/latency.py`, >= 5000 events)
- Target: `echo_stub`
- Stress generator: `echo_stub baseline (stress binary not built)`

| Mode | Events | p50 (ms) | p99 (ms) | max (ms) |
|------|--------|----------|----------|----------|
| Idle | 5000 | 0.2913 | 0.4981 | 1.2415 |
| Stress | 5000 | 0.2949 | 0.5417 | 2.1177 |

## 2. Kill/Restart Recovery (`bench/killtest.py`)
- Status: **NOT RUN** (host C binaries not built (D:\Sudharsan_Engineering\Projects\QNX-SoleGuard\soleguard-hub\build\alertd missing))

## 3. Powercut Resilience (`bench/powercut.py`)
- Status: **NOT RUN** (host C binaries not built (D:\Sudharsan_Engineering\Projects\QNX-SoleGuard\soleguard-hub\build\alertd missing))
