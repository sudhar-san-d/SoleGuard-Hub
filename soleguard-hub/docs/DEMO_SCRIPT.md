# SoleGuard Hub 3-Minute Live Demo Script (prototype, not certified)

> **Note**: All timings use fast-demo overrides (e.g., `SG_HEARTBEAT_INTERVAL_S=2 SG_ALERT_ACK_TIMEOUT_S=5`).

## 0:00 – 0:30 | Setup & Normal Fleet
1. Start the supervised hub (`supervisor` launches `sgradio`, `alertd`, and `ward-ui`).
2. Start the fleet simulator (`python3 sim/fleet_sim.py --devices 8`).
3. Point to `ward-ui` ANSI table: `"SoleGuard Hub (prototype, not certified)"`, `hub_state=OK`, all 8 devices showing `NORMAL`, `IDLE`, `OK`, and live `AGE(s)`.

## 0:30 – 1:00 | Alert Storm
1. Trigger an alert storm in `fleet_sim.py` (multiple `HIGH_RISK` alerts).
2. Show `ward-ui` updating to `ALERT(E1)` -> `ALERT(E2)` as `alertd` escalates unacked alerts and writes `journal.bin` + `status.txt`.
3. Emphasize that `ward-ui` only reads `status.txt` and cannot block `alertd`.

## 1:00 – 1:30 | Kill `ward-ui`
1. Run `kill -9 $(pidof ward-ui)`.
2. Point out that `alertd` and `sgradio` keep running and `journal.bin` continues recording alerts.
3. `supervisor` restarts `ward-ui` within `restart_delay_ms` (200 ms); the table immediately repopulates from `status.txt`.

## 1:30 – 2:00 | Kill `sgradio`
1. Run `kill -9 $(pidof sgradio)`.
2. `supervisor` restarts `sgradio` within ~200 ms; `fleet_sim.py` reconnects and `alertd` resumes receiving frames with zero lost state.

## 2:00 – 2:30 | Kill `alertd`
1. Run `kill -9 $(pidof alertd)`.
2. `supervisor` restarts `alertd` within ~200 ms.
3. `alertd` replays `journal.bin`, restores all active alerts and escalation levels, and atomically rewrites `status.txt`.
4. Verify in `ward-ui` that no alerts were lost.

## 2:30 – 3:00 | Powercut Simulation
1. Simulate a mid-write powercut by truncating/corrupting the tail of `journal.bin` and restarting `alertd`.
2. Show `alertd` skipping the corrupt tail record via CRC check, recovering all prior alerts, and resuming normal operation.
