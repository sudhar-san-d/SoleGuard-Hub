# SoleGuard Hub Status (prototype, not certified)

| Stage | Component | Status | Notes |
|-------|-----------|--------|-------|
| S1 | `common/` + unit tests | UNVERIFIED-ON-QNX | C11 code + `tests/unit/test_common.c` written; `gcc` not on PATH here (`NOT BUILT HERE`) |
| S2 | `sim/fleet_sim.py` + scenarios | PASS | 5/5 Python integration tests pass (`test_sim_protocol.py`, 0.691s) |
| S3 | `qnx/sgradio` | UNVERIFIED-ON-QNX | QNX resmgr + POSIX host mock implemented; `gcc`/`qcc` not on PATH (`NOT BUILT HERE`) |
| S4 | `qnx/alertd` | UNVERIFIED-ON-QNX | 64-device state machine, journal-first, atomic snapshot; `NOT BUILT HERE` |
| S5 | `qnx/supervisor` + `ham_glue` | UNVERIFIED-ON-QNX | Supervisor + `-DUSE_HAM` glue + `SCHED_FIFO`/`aps`; `NOT BUILT HERE` |
| S6 | `qnx/ward-ui` | UNVERIFIED-ON-QNX | Read-only ANSI UI + logger implemented; `NOT BUILT HERE` |
| S7 | `bench/` | PASS (stub) / NOT RUN (C) | `latency.py` 5000 events vs `echo_stub`: p50=0.1204ms, p99=0.6688ms, max=1.7794ms; `killtest.py` & `powercut.py` `NOT RUN` (no C binaries) |
| S8 | `bridge-fw/` + `wearable-fw/` | UNVERIFIED | ESP32 PlatformIO + `sg_link` C++ module implemented; `pio`/`g++` not on PATH |
| S9 | Optional HTTP status page | SKIPPED | S1/S3-S6/S8 not compiled here |

## UNVERIFIED-ON-QNX Items
- All `qnx/` targets (`sgradio`, `alertd`, `supervisor`, `ham_glue`, `ward-ui`, `stress`) — `qcc` and `gcc` not on PATH.
- `aps` adaptive partitioning (fallback to `SCHED_FIFO`/`SCHED_RR` priorities).
- `ham_glue` (`<ha/ham.h>`).
- `bridge-fw/` and `wearable-fw/sg_link/` (`pio` not on PATH).
