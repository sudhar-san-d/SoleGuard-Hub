# `sg_link` — SoleGuard Wearable ESP-NOW Link Module

Drop-in C++ module for the SoleGuard wearable firmware. Implements the 12-byte SoleGuard wire protocol (`docs/PROTOCOL.md`) over ESP-NOW with radio duty-cycling.

## Files
- `sg_link.h` — Public C/C++ API
- `sg_link.cpp` — Implementation (ESP-NOW + CRC16-CCITT + retry/backoff)

## Integration
1. Copy `sg_link/` into your wearable firmware `lib/` or `src/` directory.
2. Call `sg_link_init(&cfg)` in `setup()` with your `device_id`, bridge MAC, heartbeat interval, and optional RX callback.
3. Call `sg_link_tick(millis())` regularly from `loop()`.
4. Trigger events via `sg_link_send_alert(risk)`, `sg_link_send_fault(flags)`, `sg_link_send_review()`, and `sg_link_set_battery(pct)`.

## Power & Radio Behavior
- Radio is kept **off** (`WIFI_OFF`) between events by default.
- Woken only for `ALERT`, `HEARTBEAT`, `FAULT`, or `REVIEW` button events, then returned to sleep after `SG_LINK_ACK_WINDOW_MS` (default `200 ms`).
- `ALERT` frames retry with exponential backoff (`500 ms` -> `1 s` -> `2 s` -> `4 s` -> `8 s`) until `ACK_ALERT` is received for the matching `device_id` and `seq`.

## No-Op Build Flag
Compile with `-DSG_LINK_NOOP` to stub out ESP-NOW/WiFi calls when building or unit-testing without the ESP32 Arduino/ESP-IDF SDK.
