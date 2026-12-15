# SoleGuard Hub Live — Architecture

```mermaid
flowchart LR
  Fleet["fleet.py (24 virtual beds)"] -->|"12B CRC16 frames (TCP :9000)"| Sgradio["sgradio.py"]
  Sgradio -->|"Validated events (TCP :9001)"| Alertd["alertd.py"]
  Alertd -->|"fsync"| Journal["data/journal.bin"]
  Alertd -->|"atomic rename"| Status["data/status.json"]
  Status --> Uilog["uilog.py"]
  Status --> Web["webserver.py (:8080 SSE)"]
```

## What QNX 8.0 Adds That This Host Simulation Cannot Show
- **True `SCHED_FIFO` / APS Partitioning**: Host Python processes share the OS fair scheduler; QNX 8.0 enforces deterministic priority scheduling and Adaptive Partitioning (`aps`) CPU budgets.
- **Microkernel Message Passing & Resource Managers**: `/dev/soleguard` uses synchronous `MsgSend`/`MsgReceive` rather than localhost TCP.
- **Certification Path**: QNX Neutrino RTOS provides a safety-certification path; this host simulation is for functional and UX demonstration only.
