import struct
from dataclasses import dataclass
from typing import Optional, Tuple

FRAME_LEN = 12
START_BYTE = 0xA5
PROTO_VERSION = 0x01

TYPE_HEARTBEAT = 0x01
TYPE_ALERT = 0x02
TYPE_FAULT = 0x03
TYPE_REVIEW = 0x04
TYPE_ACK_ALERT = 0x10
TYPE_CMD_BUZZ = 0x20
TYPE_CMD_LED = 0x21
TYPE_BRIDGE_BTN_ACK = 0x22
TYPE_BRIDGE_HELLO = 0x23

RISK_NORMAL = 0
RISK_TEMP = 1
RISK_PRESSURE = 2
RISK_HIGH = 3

FLAG_SENSOR_FAULT = 1 << 0
FLAG_LOOSE_WRAP = 1 << 1
FLAG_LOW_BATT = 1 << 2
FLAG_BTN_REVIEW = 1 << 3


@dataclass
class Frame:
    device_id: int
    seq: int
    ftype: int
    risk: int = 0
    battery: int = 100
    flags: int = 0


def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_frame(f: Frame) -> bytes:
    body = struct.pack(
        "<BBHHBBBB",
        START_BYTE,
        PROTO_VERSION,
        f.device_id & 0xFFFF,
        f.seq & 0xFFFF,
        f.ftype & 0xFF,
        f.risk & 0xFF,
        f.battery & 0xFF,
        f.flags & 0xFF,
    )
    crc = crc16_ccitt(body[1:10])
    return body + struct.pack("<H", crc)


def decode_frame(buf: bytes) -> Tuple[Optional[Frame], int]:
    """Scan buf for a valid 12-byte frame. Returns (Frame or None, consumed_bytes)."""
    n = len(buf)
    i = 0
    while i < n:
        if buf[i] != START_BYTE:
            i += 1
            continue
        if n - i < FRAME_LEN:
            return None, i
        if buf[i + 1] == PROTO_VERSION:
            expected = crc16_ccitt(buf[i + 1 : i + 10])
            actual = struct.unpack_from("<H", buf, i + 10)[0]
            if expected == actual:
                _, _, dev_id, seq, ftype, risk, batt, flags = struct.unpack_from(
                    "<BBHHBBBB", buf, i
                )
                return Frame(dev_id, seq, ftype, risk, batt, flags), i + FRAME_LEN
        i += 1
    return None, i


class SeqTracker:
    def __init__(self) -> None:
        self.last_seq: Optional[int] = None
        self.total_gaps: int = 0

    def update(self, seq: int) -> int:
        if self.last_seq is None:
            self.last_seq = seq
            return 0
        diff = (seq - self.last_seq) & 0xFFFF
        self.last_seq = seq
        if 1 < diff < 0x8000:
            gaps = diff - 1
            self.total_gaps += gaps
            return gaps
        return 0
