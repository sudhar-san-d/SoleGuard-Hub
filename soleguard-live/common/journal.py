import os
import struct
from dataclasses import dataclass
from typing import Dict, List, Tuple
from common.core import (
    ALERT_ACKED,
    ALERT_ALERTING,
    DeviceState,
    JRN_ACK,
    JRN_ALERT,
    JRN_ESCALATE,
    JRN_FAULT,
    JRN_LOWBATT,
    JRN_RECOVER,
    JRN_SILENT,
    LINK_OK,
    LINK_SILENT,
)
from common.protocol import crc16_ccitt

JRN_MAGIC = 0x53474A31  # "SGJ1"
REC_FMT = "<IBBHHHQ10sH"
REC_SIZE = struct.calcsize(REC_FMT)  # 32 bytes


@dataclass
class JournalRecord:
    rtype: int
    esc_level: int
    device_id: int
    seq: int
    timestamp_ms: int


def pack_record(rtype: int, device_id: int, seq: int, esc_level: int, timestamp_ms: int) -> bytes:
    body = struct.pack(
        "<IBBHHHQ10s",
        JRN_MAGIC,
        rtype & 0xFF,
        esc_level & 0xFF,
        device_id & 0xFFFF,
        seq & 0xFFFF,
        0,
        timestamp_ms & 0xFFFFFFFFFFFFFFFF,
        b"\x00" * 10,
    )
    crc = crc16_ccitt(body)
    return body + struct.pack("<H", crc)


def append_record(path: str, rtype: int, device_id: int, seq: int, esc_level: int, timestamp_ms: int) -> None:
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    rec = pack_record(rtype, device_id, seq, esc_level, timestamp_ms)
    with open(path, "ab") as f:
        f.write(rec)
        f.flush()
        if rtype in (JRN_ALERT, JRN_ACK, JRN_ESCALATE):
            os.fsync(f.fileno())


def replay_journal(path: str, devices: Dict[int, DeviceState]) -> Tuple[List[JournalRecord], int]:
    records: List[JournalRecord] = []
    corrupt_count = 0
    if not os.path.exists(path):
        return records, corrupt_count

    with open(path, "rb") as f:
        data = f.read()

    offset = 0
    n = len(data)
    while offset < n:
        chunk = data[offset : offset + REC_SIZE]
        if len(chunk) < REC_SIZE:
            corrupt_count += 1
            break
        magic, rtype, esc, dev_id, seq, _, ts_ms, _, crc = struct.unpack(REC_FMT, chunk)
        if magic != JRN_MAGIC or crc != crc16_ccitt(chunk[:-2]):
            corrupt_count += 1
            break
        records.append(JournalRecord(rtype, esc, dev_id, seq, ts_ms))
        dev = devices.setdefault(dev_id, DeviceState(device_id=dev_id, last_rx_ms=ts_ms))
        if rtype == JRN_ALERT:
            dev.alert_state = ALERT_ALERTING
            dev.esc_level = esc or 1
            dev.alert_start_ms = ts_ms
            dev.last_esc_ms = ts_ms
            dev.last_alert_seq = seq
        elif rtype == JRN_ESCALATE:
            dev.alert_state = ALERT_ALERTING
            dev.esc_level = esc
            dev.last_esc_ms = ts_ms
        elif rtype == JRN_ACK:
            dev.alert_state = ALERT_ACKED
            dev.acked_ms = ts_ms
            dev.esc_level = 0
            dev.unacked = False
        elif rtype == JRN_SILENT:
            dev.link_state = LINK_SILENT
        elif rtype == JRN_RECOVER:
            dev.link_state = LINK_OK
        elif rtype == JRN_LOWBATT:
            dev.lowbatt = True
        elif rtype == JRN_FAULT:
            dev.fault = True
        offset += REC_SIZE

    return records, corrupt_count
