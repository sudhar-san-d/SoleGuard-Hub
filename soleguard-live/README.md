# SoleGuard Hub Live (Host Simulation, Prototype — Not Certified)

> **SIMULATION** — virtual wearables, hub logic running as host processes. Not running on QNX. Prototype, not certified.

## 3-Command Quick Start
```bash
cd soleguard-live
python run.py
# Open http://127.0.0.1:8080 (or http://127.0.0.1:8080/?autoplay=1 for the 9-step guided demo)
```

## Taking Screenshots
1. Open `http://127.0.0.1:8080/?autoplay=1` at `1920x1080`.
2. Each of the 9 steps pauses for 10 seconds with a caption bar and self-labeled page title (`STEP n — <name>`).
3. Run `python tools/shots_checklist.py` for the 9-shot filename checklist.

## Mapping to QNX 8.0
- `sgradio` -> `/dev/soleguard` resource manager
- `alertd` -> critical `SCHED_FIFO` alert daemon
- `supervisor` -> `supervisor` / HAM (`ha/ham.h`)
- `uilog` + `webserver` -> non-critical `SCHED_RR` UI/logging

## Hardware Lab (Virtual Bench)
> **VIRTUAL HARDWARE MODEL** — not an emulator of the Raspberry Pi, ESP32 or QNX. Hub logic runs as host processes. Prototype, not certified.

- **Simulated**: Raspberry Pi 4, ESP32 bridge, buzzer, RGB LED, ACK button, and 3 wearable pods (threshold stub; real firmware uses Random Forest).
- **Real**: 12-byte CRC16-CCITT frames, `sgradio` -> `alertd` -> `journal.bin` pipeline, and `/api/hw` + `/api/hw/diagram` endpoints.
- **Wiring (design)**: `Pi pin 8 (GPIO14_TXD) -> Bridge RX`, `Bridge TX -> Pi pin 10 (GPIO15_RXD)`, `Pi pin 6 (GND) -> Bridge GND`, `Pi pin 1 (3V3) -> Bridge 3V3`.
