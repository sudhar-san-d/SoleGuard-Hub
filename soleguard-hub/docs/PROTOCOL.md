# SoleGuard Hub Wire & Snapshot Protocol (prototype, not certified)

## 1. Wire Frame Format (12 bytes, little-endian)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 1 | `start` | Always `0xA5` |
| 1 | 1 | `version` | Always `0x01` |
| 2..3 | 2 | `device_id` | `uint16_t` LE (`0` = bridge itself) |
| 4..5 | 2 | `seq` | `uint16_t` LE, per-sender sequence number |
| 6 | 1 | `type` | Frame type (see below) |
| 7 | 1 | `risk` | `0`=normal, `1`=temp warn, `2`=pressure warn, `3`=high risk; or cmd param |
| 8 | 1 | `battery` | `0..100` percent |
| 9 | 1 | `flags` | Bitfield: bit0=`sensor_fault`, bit1=`loose_wrap`, bit2=`low_batt`, bit3=`button_review` |
| 10..11 | 2 | `crc` | `uint16_t` LE, CRC16-CCITT (poly `0x1021`, init `0xFFFF`) over bytes `1..9` |

## 2. Frame Types

### Wearable -> Hub
- `0x01` `HEARTBEAT`: Periodic liveness and battery update.
- `0x02` `ALERT`: High-risk alert (`risk=3`).
- `0x03` `FAULT`: Sensor/hardware fault (`flags` bit0/bit1).
- `0x04` `REVIEW`: Patient-requested review (`flags` bit3).

### Hub -> Wearable
- `0x10` `ACK_ALERT`: Acknowledges receipt of `ALERT` for `device_id` and `seq`.

### Hub -> Bridge
- `0x20` `CMD_BUZZ`: Drive bridge buzzer; `risk` field carries duration/level (`0`=off, `1..3`=escalation level, `4`=silent-device pattern).
- `0x21` `CMD_LED`: Drive bridge status LED; `risk` field carries color/pattern (`0`=off, `1`=green, `2`=amber, `3`=red).

### Bridge -> Hub
- `0x22` `BRIDGE_BTN_ACK`: Staff pressed acknowledge button on bridge. `device_id` = patient acknowledged (`0` = all).
- `0x23` `BRIDGE_HELLO`: Bridge startup / keepalive (`device_id=0`).

## 3. Resynchronization & Timestamps
- Receiver scans byte-by-byte for `0xA5` and `version == 0x01`.
- If CRC16-CCITT over bytes `1..9` fails, advance 1 byte and continue scanning.
- Wearable timestamps are untrusted; the hub timestamps all events on receive using `CLOCK_MONOTONIC` (or monotonic ms).

## 4. Status Snapshot Format (`status_path`)
Written atomically by `alertd` (write to `<status_path>.tmp`, `rename()` to `<status_path>`).
Plain-text `key=value` lines:

```
hub_state=OK|DEGRADED
hub_time_ms=<uint64>
device_count=<uint32>
device=<id>,link=<OK|SILENT>,alert=<IDLE|ALERTING|ACKED>,esc=<0..3>,unacked=<0|1>,risk=<0..3>,batt=<0..100>,flags=<hex>,last_rx_ms=<uint64>
```
One `device=...` line per active device. `ward-ui` reads this file only.
