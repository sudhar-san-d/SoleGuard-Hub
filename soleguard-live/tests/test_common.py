import os
import random
import tempfile
import unittest

from common.config import Config, load_config
from common.core import (
    ALERT_ACKED,
    ALERT_ALERTING,
    ALERT_IDLE,
    DeviceState,
    HUB_DEGRADED,
    HUB_OK,
    JRN_ACK,
    JRN_ALERT,
    LINK_OK,
    LINK_SILENT,
    on_ack,
    on_event,
    tick,
)
from common.journal import append_record, replay_journal
from common.protocol import (
    FRAME_LEN,
    Frame,
    RISK_HIGH,
    RISK_NORMAL,
    SeqTracker,
    TYPE_ALERT,
    TYPE_FAULT,
    TYPE_HEARTBEAT,
    decode_frame,
    encode_frame,
)


class TestCommon(unittest.TestCase):
    def test_proto_roundtrip_and_resync(self) -> None:
        f = Frame(device_id=7, seq=42, ftype=TYPE_ALERT, risk=RISK_HIGH, battery=88, flags=0)
        raw = b"\x00\xA5\x99" + encode_frame(f)
        out, consumed = decode_frame(raw)
        self.assertIsNotNone(out)
        self.assertEqual(consumed, 3 + FRAME_LEN)
        self.assertEqual(out.device_id, 7)
        self.assertEqual(out.seq, 42)

    def test_fuzz_100k(self) -> None:
        rng = random.Random(12345)
        for _ in range(100_000):
            length = rng.randint(0, 32)
            buf = rng.randbytes(length)
            _, consumed = decode_frame(buf)
            self.assertLessEqual(consumed, length)

    def test_seq_tracker(self) -> None:
        trk = SeqTracker()
        self.assertEqual(trk.update(10), 0)
        self.assertEqual(trk.update(11), 0)
        self.assertEqual(trk.update(14), 2)
        self.assertEqual(trk.total_gaps, 2)

    def test_state_machine_all_rules(self) -> None:
        cfg = Config(heartbeat_interval_s=2, silent_after_missed=3, alert_ack_timeout_s=5,
                     escalation_max_levels=3, alert_cooldown_s=10, lowbatt_pct=20)
        dev = DeviceState(device_id=1, last_rx_ms=1000)

        # ALERT -> ALERTING
        act = on_event(dev, Frame(1, 1, TYPE_ALERT, RISK_HIGH, 90, 0), 2000, cfg)
        self.assertEqual(dev.alert_state, ALERT_ALERTING)
        self.assertEqual(act.ack_wearable, (1, 1))
        self.assertEqual(act.buzz_level, 1)

        # Duplicate ALERT -> idempotent, re-ACKs, no re-buzz
        act = on_event(dev, Frame(1, 1, TYPE_ALERT, RISK_HIGH, 90, 0), 2500, cfg)
        self.assertEqual(act.ack_wearable, (1, 1))
        self.assertIsNone(act.buzz_level)

        # Escalation up to max + UNACKED
        act = tick(dev, 7000, HUB_OK, cfg)
        self.assertEqual(dev.esc_level, 2)
        act = tick(dev, 12000, HUB_OK, cfg)
        self.assertEqual(dev.esc_level, 3)
        act = tick(dev, 17000, HUB_OK, cfg)
        self.assertTrue(dev.unacked)

        # ACK -> ACKED
        act = on_ack(dev, 18000)
        self.assertEqual(dev.alert_state, ALERT_ACKED)
        self.assertEqual(act.buzz_level, 0)

        # Cooldown -> IDLE
        tick(dev, 28000, HUB_OK, cfg)
        self.assertEqual(dev.alert_state, ALERT_IDLE)

        # Refresh liveness, then DEGRADED freezes liveness
        on_event(dev, Frame(1, 10, TYPE_HEARTBEAT, RISK_NORMAL, 90, 0), 29000, cfg)
        self.assertEqual(dev.link_state, LINK_OK)
        tick(dev, 100000, HUB_DEGRADED, cfg)
        self.assertEqual(dev.link_state, LINK_OK)

        # OK detects SILENT
        act = tick(dev, 100000, HUB_OK, cfg)
        self.assertEqual(dev.link_state, LINK_SILENT)
        self.assertEqual(act.buzz_level, 4)

        # Heartbeat recovers + lowbatt + fault
        on_event(dev, Frame(1, 2, TYPE_HEARTBEAT, RISK_NORMAL, 15, 0), 101000, cfg)
        self.assertEqual(dev.link_state, LINK_OK)
        self.assertTrue(dev.lowbatt)

        on_event(dev, Frame(1, 3, TYPE_FAULT, RISK_NORMAL, 15, 1), 102000, cfg)
        self.assertTrue(dev.fault)

    def test_journal_replay_and_powercut_tail(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            jpath = os.path.join(tmp, "journal.bin")
            append_record(jpath, JRN_ALERT, 5, 1, 1, 1000)
            append_record(jpath, JRN_ALERT, 6, 1, 1, 2000)
            append_record(jpath, JRN_ACK, 5, 0, 0, 3000)
            # Simulate mid-write powercut corrupt tail
            with open(jpath, "ab") as f:
                f.write(b"\xDE\xAD\xBE\xEF")
            devs = {}
            recs, corrupt = replay_journal(jpath, devs)
            self.assertEqual(len(recs), 3)
            self.assertEqual(corrupt, 1)
            self.assertEqual(devs[5].alert_state, ALERT_ACKED)
            self.assertEqual(devs[6].alert_state, ALERT_ALERTING)

    def test_config_fast_mode(self) -> None:
        os.environ["SG_FAST"] = "1"
        cfg = load_config("nonexistent.json")
        self.assertEqual(cfg.heartbeat_interval_s, 3)
        os.environ.pop("SG_FAST", None)


if __name__ == "__main__":
    unittest.main()
