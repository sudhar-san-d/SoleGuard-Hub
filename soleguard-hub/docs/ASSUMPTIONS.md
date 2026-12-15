# SoleGuard Hub Assumptions (prototype, not certified)

1. **Host toolchain**: `gcc`, `make`, `qcc`, and `pio` are not installed on PATH in this build environment (Windows with Python 3.12/3.15 and Git). C code is written to strict C11/POSIX/QNX Neutrino standards, and Python simulation/integration/benchmark scripts are executed where possible. C compilation and QNX builds are marked `NOT BUILT HERE` / `UNVERIFIED-ON-QNX` in `docs/STATUS.md`.
2. **CRC16-CCITT**: Standard CCITT-FALSE (`poly=0x1021`, `init=0xFFFF`, `xorout=0x0000`, non-reflected) over frame bytes `1..9`.
3. **Environment overrides**: Any `*_s` config key can be overridden via `SG_<UPPERCASE_KEY>` environment variable (e.g., `SG_HEARTBEAT_INTERVAL_S=2`).
4. **Journal record**: Fixed 32-byte record with magic `0x53474A31` ("SGJ1"), `type`, `device_id`, `seq`, `esc_level`, `timestamp_ms`, and `crc32` (or `crc16` + padding) so `replay` can detect and skip corrupt tail records.
5. **No clinical claims**: All outputs, docs, and UI labels state "prototype, not certified".
