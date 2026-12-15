# SoleGuard Hub (prototype, not certified)

> **Disclaimer**: SoleGuard Hub is a **prototype, not certified** for clinical or medical use.

A mixed-criticality ward-monitoring hub targeting QNX Neutrino RTOS, separating transport (`sgradio`), critical alert/journal state (`alertd`), process supervision (`supervisor`), and best-effort terminal display (`ward-ui`).

## Quick Start

### 1. Build & Run Unit Tests (Host)
```sh
cd soleguard-hub
make test
```

### 2. Build QNX Targets (with QNX SDP sourced)
```sh
cd soleguard-hub/qnx/ward-ui
make
```
*(See `qnx/sgradio/`, `qnx/alertd/`, and `qnx/supervisor/` for the other QNX components.)*

### 3. Run `ward-ui` Standalone
`ward-ui` reads `status_path` from `config/soleguard.conf` (default `/data/soleguard/status.txt`) and never blocks `alertd`:
```sh
./ward-ui -c config/soleguard.conf -l /tmp/ward_ui.log -i 500
```
Use `-1` to render a single snapshot and exit.

### 4. Configuration
Edit `config/soleguard.conf` or override any `*_s` key via environment variables:
```sh
export SG_HEARTBEAT_INTERVAL_S=2
export SG_ALERT_ACK_TIMEOUT_S=5
```

## Documentation
- [ARCHITECTURE.md](docs/ARCHITECTURE.md) — System diagram, mixed-criticality rationale, and QNX vs. Linux+PREEMPT_RT.
- [PROTOCOL.md](docs/PROTOCOL.md) — 12-byte wire frame format and atomic `status.txt` snapshot format.
- [TEST_PLAN.md](docs/TEST_PLAN.md) — Unit, integration, kill-test, powercut, and latency tests.
- [DEMO_SCRIPT.md](docs/DEMO_SCRIPT.md) — 3-minute live fault-injection demo.
