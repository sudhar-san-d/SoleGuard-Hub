# SoleGuard Hub Architecture (prototype, not certified)

> **Disclaimer**: SoleGuard Hub is a **prototype, not certified** for clinical or medical use. No clinical claims are made.

## 1. System Architecture

```mermaid
flowchart LR
    W["Wearables / Fleet Sim\n(12-byte CRC16 frames)"] -->|TCP / Serial| R["sgradio\n(Transport & Framing)"]
    R -->|IPC / Pipe| A["alertd (Critical)\n(State Machine, Journal, Escalation)"]
    A -->|Atomic rename()| S["status.txt\n(Snapshot)"]
    A -->|fsync()| J["journal.bin\n(Append-only 32B records)"]
    S -->|Read-only| U["ward-ui (Best-Effort)\n(ANSI Terminal Table + Log)"]
    SUP["supervisor / HAM\n(Process Watchdog)"] -.->|Monitors & Restarts| R
    SUP -.->|Monitors & Restarts| A
    SUP -.->|Monitors & Restarts| U
```

### Process Boundaries
1. **`sgradio` (Medium Criticality)**: Owns the transport (TCP or UART/serial bridge), performs byte-by-byte `0xA5 0x01` resynchronization and CRC16-CCITT validation, and forwards valid frames to `alertd`.
2. **`alertd` (High Criticality)**: Owns the device state machine (`sg_core`), monotonic timestamps (`CLOCK_MONOTONIC`), alert escalation, `fsync()`-backed binary journal (`journal.bin`), and atomic status snapshot (`status.txt.tmp` -> `rename()` -> `status.txt`).
3. **`ward-ui` (Low / Best-Effort Criticality)**: Polls `status.txt` read-only at 500 ms intervals, renders an ANSI terminal table, and appends state changes to a human-readable log. It **never** communicates with `alertd` over IPC or holds locks that could block `alertd`.
4. **`supervisor` / HAM**: Launches and monitors `sgradio`, `alertd`, and `ward-ui`, restarting any crashed process within `restart_delay_ms` (default 200 ms) without interrupting the other processes.

## 2. Mixed-Criticality Rationale

In a ward-monitoring hub, different functions have different failure consequences:
- **Critical path (`alertd`)**: Receiving an alert, persisting it to `journal.bin`, and driving escalation/acknowledgment must continue even under heavy UI load, transport reconnects, or malformed wire bytes.
- **Best-effort path (`ward-ui`)**: Rendering a terminal table is useful for operators, but a slow terminal, a crashed UI, or a log-disk hiccup must never delay `alertd`.

Separating these into distinct OS processes with priority/partition isolation ensures that:
- A crash or hang in `ward-ui` cannot corrupt `alertd` memory or stall alert escalation.
- `alertd` recovers its state from `journal.bin` on restart, skipping any corrupt tail record via per-record CRC.
- `ward-ui` only reads `status.txt` via atomic `rename()`, so it never sees half-written state and never blocks `alertd`.

## 3. Why QNX Neutrino (and Honest Comparison with Linux + PREEMPT_RT)

SoleGuard Hub targets **QNX Neutrino RTOS** for the following architectural properties:
- **Microkernel Process Isolation**: Drivers, filesystem, networking, `sgradio`, `alertd`, and `ward-ui` run in separate MMU-protected address spaces. A fault in `sgradio` or `ward-ui` cannot corrupt `alertd`.
- **Supervised Restart (HAM / `supervisor`)**: QNX's High Availability Manager (HAM) and process-level supervision allow deterministic, sub-second restart of individual services (`sgradio`, `alertd`, `ward-ui`) while preserving sibling processes.
- **Priority & Adaptive Partition Scheduling (APS)**: `alertd` runs at a higher real-time priority (`alertd_priority=30`) than `ward-ui` (`ui_priority=10`), and APS can reserve a guaranteed CPU budget (`critical_cpu_pct=40`) for `alertd` even during an alert storm or UI/logging spike.
- **Certification Path**: QNX Neutrino provides a well-established safety/medical certification pedigree (e.g., IEC 62304 / ISO 13485 / IEC 61508 artifacts) if a future productized version ever pursued regulatory clearance.

**Honest caveat**: Linux with `PREEMPT_RT`, `cgroups` (CPU bandwidth/shares), `SCHED_FIFO`/`SCHED_RR`, and `systemd` service restarts can approximate much of this behavior for prototypes and non-certified deployments. QNX's advantage is its smaller microkernel TCB, strict message-passing isolation, and commercial certification artifacts—none of which are claimed as active or certified in this prototype.
