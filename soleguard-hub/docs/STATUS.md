# SoleGuard Hub Status (prototype, not certified)

| Stage | Component | Status | Notes |
|-------|-----------|--------|-------|
| S1 | `common/` + unit tests | IN PROGRESS | C11 code written; `gcc` not on PATH in this environment |
| S2 | `sim/fleet_sim.py` + scenarios | PENDING | |
| S3 | `qnx/sgradio` | PENDING | |
| S4 | `qnx/alertd` | PENDING | |
| S5 | `qnx/supervisor` + `ham_glue` | PENDING | |
| S6 | `qnx/ward-ui` | PENDING | |
| S7 | `bench/` | PENDING | |
| S8 | `bridge-fw/` + `wearable-fw/` | PENDING | |
| S9 | Optional HTTP status page | PENDING | |

## UNVERIFIED-ON-QNX Items
- All `qnx/` targets (`qcc` not on PATH).
- `aps` adaptive partitioning (fallback to priorities documented).
- `ham_glue` (`<ha/ham.h>`).
