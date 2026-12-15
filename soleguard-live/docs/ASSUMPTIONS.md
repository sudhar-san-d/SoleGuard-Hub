# SoleGuard Hub Live — Assumptions (Prototype, Not Certified)

1. **Host Simulation**: All processes run as standard Python 3.12+ OS processes on `127.0.0.1` TCP sockets. Not running on QNX 8.0.
2. **Fast Demo Mode (`SG_FAST=1`)**: Enabled by default in `run.py` so `heartbeat_interval_s=3`, `alert_ack_timeout_s=8`, `alert_cooldown_s=15`, `silent_after_missed=3` (9s silent timeout).
3. **CRC16-CCITT**: Standard CCITT-FALSE (`poly=0x1021`, `init=0xFFFF`) over frame bytes `1..9`.
4. **Cross-platform Process Kill**: Uses `subprocess.Popen.terminate()` / `kill()` (no `psutil`, no Unix-only signals).
5. **No Clinical Claims**: All patient names are fictional aliases; all latency numbers are labeled "host simulation".
