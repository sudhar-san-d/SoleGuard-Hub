# SoleGuard Hub Verification Report (prototype, not certified)

## 1. Baseline Environment
- **OS**: Windows (local host)
- **Starting commit**: `fcd2761` (`git status` clean)
- **Python**: `Python 3.12.8` (`python`), `Python 3.15.1` (`python3`)
- **C/C++ Compilers**: `gcc` NOT on PATH, `clang` NOT on PATH, `make` NOT on PATH
- **QNX / Firmware / Static Tools**: `qcc` NOT on PATH, `pio` (PlatformIO) NOT on PATH, `cppcheck` NOT on PATH, `clang-tidy` NOT on PATH

## 2. Per-Step Verification Table

| Step | Description | Result | Notes / Counts |
|------|-------------|--------|----------------|
| 1. Baseline | Environment & git status | PASS | Windows, Python 3.12.8, commit `fcd2761` |
| 2. Clean Build | `make clean && make host` + sanitizers | NOT BUILT HERE | `gcc`/`clang`/`make` not on PATH |
| 3. Unit Tests | `tests/unit/test_common.c` | NOT RUN | `gcc` not on PATH |
| 4. Integration | `tests/integration/test_sim_protocol.py` x20 | PASS | 20/20 runs passed (5/5 tests per run = 100/100 test cases, 0 flaky) against `sim/echo_stub.py` |
| 5. Fault Tests | Kill 100x, Powercut 200x, Transport faults | NOT RUN | Host C binaries (`sgradio`, `alertd`, `supervisor`) not built (`gcc` not on PATH) |
| 6. Benchmarks | `bench/report.py` (`latency.py`, `killtest.py`, `powercut.py`) | PASS (stub) / NOT RUN (C) | `latency.py` 5000 events vs `echo_stub` (host Windows, NOT QNX, NOT hardware): Idle p50=0.2913ms, p99=0.4981ms, max=1.2415ms; Stress p50=0.2949ms, p99=0.5417ms, max=2.1177ms. `killtest.py` & `powercut.py`: `NOT RUN` |
| 7. Static Checks | Grep for allocs, TODOs, clinical claims | PASS | 0 dynamic allocs in `alertd.c`, 0 `TODO`/`FIXME`, 0 clinical claims; `cppcheck`/`clang-tidy` not installed |
| 8. Firmware & QNX | PlatformIO & `qcc` review | UNVERIFIED / NOT BUILT HERE | `pio` and `qcc` not on PATH; QNX APIs reviewed by inspection (see below) |
| 9. Doc Consistency | README & docs check | PASS | Docs match implemented files and mark unbuilt targets honestly |

## 3. Defects Found & Fixed
- None in Python simulation/integration/benchmark suite (20/20 runs passed).
- Contract changes: **None**.

## 4. KNOWN ISSUES
- **C/C++ & QNX Compilation**: `gcc`, `clang`, `make`, `qcc`, and `pio` are not installed on PATH in this Windows environment, so C unit tests, host C fault tests (`killtest.py`, `powercut.py`), QNX targets, and ESP32 firmware builds were not executed here.

## 5. UNVERIFIED-ON-QNX (Read-Through Review)
- `qnx/sgradio/sgradio.c:301-401`: `dispatch_create()`, `iofunc_func_init()`, `iofunc_attr_init()`, `resmgr_attach()`, `dispatch_context_alloc()`, `dispatch_block()`, `dispatch_handler()`, `iofunc_read_verify()`, `iofunc_write_verify()`, `resmgr_msgread()`, `iofunc_devctl_default()` — verify QNX 8.0 resource manager signatures and `DCMD_SG_GET_STATS` (`__DIOF`) behavior.
- `qnx/supervisor/supervisor.c:29,61-75,137-139`: `<sys/sched_aps.h>`, `APS_INIT_DATA()`, `SchedCtl(SCHED_APS_JOIN_PARTITION, ...)`, `SCHED_FIFO` / `SCHED_RR` — verify APS partition ID 1 creation in `soleguard.build` and priority permissions.
- `qnx/ham_glue/ham_glue.c:13-38`: `ham_connect()`, `ham_attach_self()`, `ham_condition()`, `ham_action_restart()`, `ham_disconnect()` — verify `-DUSE_HAM` build against `<ha/ham.h>` and `-lham`.

## 6. Prioritized Checklist for Real QNX & Hardware
1. On Linux/WSL or QNX host with `gcc`: run `make clean && make host && make test` (including `-fsanitize=address,undefined`).
2. Run `bench/killtest.py` and `bench/powercut.py` against the compiled host C binaries.
3. On QNX 8.0 SDP (`qnxsdp-env.sh`): compile `qnx/*` with `qcc`, boot QEMU (`mkqnximage`), and verify `/dev/soleguard`, `alertd` journal replay, `supervisor` restarts, and `SCHED_FIFO`/`aps`.
4. With PlatformIO (`pio run`): compile `bridge-fw/` and `wearable-fw/sg_link/` and test on ESP32 hardware.
