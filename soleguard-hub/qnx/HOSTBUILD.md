# Host Build & Run Guide (`sgradio` + `alertd` + `supervisor`)

All QNX core daemons compile and run on a standard POSIX host (Linux / macOS) using `#ifndef __QNXNTO__` fallbacks:
- `sgradio` listens on a UNIX domain socket (`/tmp/soleguard.sock` by default, or `SG_DEV_PATH` / `-d <path>`) instead of `/dev/soleguard`.
- `alertd` connects to that UNIX domain socket, drives `sg_core`, writes the `fsync`ed journal, and atomically updates `status_path`.
- `supervisor` forks/execs `sgradio`, `alertd`, and `ward-ui` with restart-on-exit.

## Build
```sh
make -C qnx/sgradio
make -C qnx/alertd
make -C qnx/supervisor
make -C qnx/ham_glue
```

## Run Manually
1. Start `sgradio` pointing at a TCP bridge or simulator:
   ```sh
   ./qnx/sgradio/sgradio -t tcp:127.0.0.1:5555 -d /tmp/soleguard.sock
   ```
2. Start `alertd`:
   ```sh
   ./qnx/alertd/alertd -d /tmp/soleguard.sock -c config/soleguard.conf
   ```
3. Or run `supervisor` (set `SG_SGRADIO_BIN`, `SG_ALERTD_BIN`, `SG_UI_BIN` if binaries are not in the current directory):
   ```sh
   SG_SGRADIO_BIN=./qnx/sgradio/sgradio \
   SG_ALERTD_BIN=./qnx/alertd/alertd \
   SG_UI_BIN=./qnx/ward-ui/ward-ui \
   ./qnx/supervisor/supervisor -c config/soleguard.conf
   ```
