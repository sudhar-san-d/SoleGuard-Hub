import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import unittest

from common.core import ALERT_ALERTING, JRN_ALERT
from common.journal import append_record, replay_journal
from common.protocol import Frame, RISK_HIGH, TYPE_ALERT, encode_frame


class TestIntegration(unittest.TestCase):
    def test_real_processes_storm_and_kill_alertd(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            env = os.environ.copy()
            env["SG_FAST"] = "1"
            env["SG_DATA_DIR"] = tmp
            env["SG_SGRADIO_PORT"] = "19000"
            env["SG_ALERTD_PORT"] = "19001"

            sgradio = subprocess.Popen([sys.executable, "processes/sgradio.py"], env=env)
            alertd = subprocess.Popen([sys.executable, "processes/alertd.py"], env=env)
            try:
                time.sleep(0.8)
                with socket.create_connection(("127.0.0.1", 19000), timeout=2.0) as s:
                    for dev_id in range(1, 13):
                        s.sendall(encode_frame(Frame(dev_id, 1, TYPE_ALERT, RISK_HIGH, 90, 0)))
                time.sleep(0.8)

                # Kill alertd and restart it
                alertd.terminate()
                alertd.wait(timeout=3)
                alertd = subprocess.Popen([sys.executable, "processes/alertd.py"], env=env)
                time.sleep(0.8)

                with open(os.path.join(tmp, "status.json"), "r", encoding="utf-8") as f:
                    st = json.load(f)
                alerting = sum(1 for d in st["devices"].values() if d["alert_state"] == ALERT_ALERTING)
                self.assertEqual(alerting, 12)
            finally:
                alertd.terminate()
                sgradio.terminate()
                alertd.wait(timeout=3)
                sgradio.wait(timeout=3)

    def test_powercut_100_times(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            jpath = os.path.join(tmp, "journal.bin")
            for i in range(1, 101):
                append_record(jpath, JRN_ALERT, (i % 24) + 1, i, 1, 1000 + i)
                with open(jpath, "ab") as f:
                    f.write(b"\xAA\x55\x00")
                devs = {}
                recs, corrupt = replay_journal(jpath, devs)
                self.assertGreaterEqual(len(recs), 1)
                self.assertEqual(corrupt, 1)
                # Strip the 3 corrupt bytes before next iteration
                with open(jpath, "rb+") as f:
                    f.seek(-3, os.SEEK_END)
                    f.truncate()


if __name__ == "__main__":
    unittest.main()
