# SoleGuard Hub Test Plan (prototype, not certified)

## 1. Unit Tests
- **Target**: `common/` (`sg_proto`, `sg_core`, `sg_journal`, `sg_conf`) via `make test` (`tests/unit/test_common.c`).
- **Coverage**:
  - `sg_proto`: 12-byte frame encode/decode, CRC16-CCITT (`0x1021`, init `0xFFFF`) verification, byte-by-byte resynchronization across garbage bytes.
  - `sg_core`: Device registration up to `max_devices` (64), `HEARTBEAT` -> `OK`, missed heartbeats -> `SILENT` after `silent_after_missed`, `ALERT` -> `ALERTING` + escalation levels `1..3`, `ACK` -> `ACKED`, cooldown handling.
  - `sg_journal`: Append 32-byte `SGJ1` records, replay valid records, detect and skip corrupt tail record.
  - `sg_conf`: Default values, `soleguard.conf` line parsing, `SG_*` environment variable overrides.

## 2. Integration Tests
- **Target**: `sim/fleet_sim.py` + `sgradio` + `alertd` + `ward-ui`.
- **Scenarios**:
  - **Normal fleet**: 16+ simulated wearables sending periodic `HEARTBEAT` frames; verify `status.txt` updates and `ward-ui` renders all devices as `NORMAL` / `OK`.
  - **Alert storm**: Burst of `ALERT` frames across multiple devices; verify `alertd` persists every alert to `journal.bin`, escalates unacked alerts, and `ward-ui` displays `ALERT(E1..E3)` without stalling `alertd`.
  - **Link silence**: Stop heartbeats for one device; verify `link=SILENT` after `silent_after_missed * heartbeat_interval_s`.

## 3. Kill Tests (Fault Injection)
- **Kill `ward-ui`** (`kill -9 $(pidof ward-ui)`):
  - Expected: `alertd` and `sgradio` continue uninterrupted; `supervisor` restarts `ward-ui` within `restart_delay_ms` (200 ms); UI resumes rendering from `status.txt`.
- **Kill `sgradio`** (`kill -9 $(pidof sgradio)`):
  - Expected: `alertd` preserves state; `supervisor` restarts `sgradio`; wearables/sim reconnect and resume heartbeats/alerts.
- **Kill `alertd`** (`kill -9 $(pidof alertd)`):
  - Expected: `supervisor` restarts `alertd` within `restart_delay_ms`; `alertd` replays `journal.bin` and restores active alerts/state; `status.txt` is atomically rewritten.

## 4. Powercut / Corrupt-Tail Recovery Test
- **Procedure**: Append a truncated or bit-flipped 32-byte record to the end of `journal.bin`, then start `alertd` (or run `sg_journal` replay).
- **Expected**: `alertd` replays all valid prior records, detects the corrupt tail CRC, skips the corrupt record, and continues operating without crashing or losing prior alerts.

## 5. Latency & Scheduling Test
- **Procedure**: Run `bench/report.py` (or timestamped `ALERT` -> `journal.bin` `fsync()` + `status.txt` `rename()` measurement) under:
  1. Idle load.
  2. Heavy UI/logging load (high-frequency `ward-ui` refresh).
- **Expected**: `alertd` alert-to-journal latency remains bounded and unaffected by `ward-ui` load due to process isolation, priority (`alertd_priority=30` > `ui_priority=10`), and QNX APS (`critical_cpu_pct=40`).
