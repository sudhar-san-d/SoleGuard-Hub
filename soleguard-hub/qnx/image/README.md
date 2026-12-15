# SoleGuard QNX Image Notes (QEMU & Raspberry Pi 4)

## QEMU (x86_64)
1. Source your QNX SDP environment (`source ~/qnx710/qnxsdp-env.sh` or `qnx800`).
2. Cross-compile `sgradio`, `alertd`, `supervisor` with `CC=ntox86_64-gcc`.
3. Include `soleguard.build` in your `mkqnximage` / `mkifs` image.
4. Boot QEMU with a serial or TCP bridge forwarded to `sgradio` (e.g., `-serial tcp:127.0.0.1:5555,server,nowait`).

## Raspberry Pi 4 (aarch64le)
1. Cross-compile with `CC=ntoaarch64-gcc`.
2. Use the QNX RPi4 BSP `devc-serminiuart` or USB-UART (`devc-serpl011` / `devc-serusb`) for `serial:/dev/ser1:115200`.
3. Ensure `/var/soleguard` (or configured `journal_path` / `status_path`) is on a writable persistent filesystem (e.g., `devb-sdmmc` + `fs-qnx6`).
4. Hardware watchdog (`/dev/watchdog`) can be enabled in `soleguard.conf` with `watchdog_enabled=1`.
