# SoleGuard Hub Live — Wire & Journal Protocol

## 1. 12-Byte Little-Endian Frame
- `[0]` `0xA5` start byte
- `[1]` `0x01` protocol version
- `[2..3]` `device_id` (`uint16` LE, `0` = bridge)
- `[4..5]` `seq` (`uint16` LE, per-sender)
- `[6]` `type`: `0x01` HEARTBEAT, `0x02` ALERT, `0x03` FAULT, `0x04` REVIEW, `0x10` ACK_ALERT, `0x20` CMD_BUZZ, `0x21` CMD_LED, `0x22` BRIDGE_BTN_ACK, `0x23` BRIDGE_HELLO
- `[7]` `risk`: `0` normal, `1` temp warn, `2` pressure warn, `3` high risk (or cmd param)
- `[8]` `battery`: `0..100`
- `[9]` `flags`: bit0 `sensor_fault`, bit1 `loose_wrap`, bit2 `low_batt`, bit3 `button_review`
- `[10..11]` `crc16` (`uint16` LE, CRC16-CCITT over bytes `1..9`)

## 2. Journal Record (32 bytes, fixed-size)
- Magic `0x53474A31` (`SGJ1`), `type` (`u8`), `esc_level` (`u8`), `device_id` (`u16`), `seq` (`u16`), `reserved` (`u16`), `timestamp_ms` (`u64`), `pad[10]`, `crc16` (`u16` over bytes `0..29`).
- `fsync()` after every `ALERT`, `ACK`, and `ESCALATE` record.
