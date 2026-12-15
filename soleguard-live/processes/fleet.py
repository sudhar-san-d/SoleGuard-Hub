import json
import os
import random
import socket
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from common.config import load_config
from common.protocol import (
    FLAG_LOOSE_WRAP,
    FLAG_SENSOR_FAULT,
    FRAME_LEN,
    Frame,
    RISK_HIGH,
    RISK_NORMAL,
    TYPE_ACK_ALERT,
    TYPE_ALERT,
    TYPE_BRIDGE_BTN_ACK,
    TYPE_FAULT,
    TYPE_HEARTBEAT,
    decode_frame,
    encode_frame,
)
from processes.hw_model import compute_risk, load_hw_state, save_hw_state

BED_NAMES = [
    "A. Kumar", "M. Patel", "R. Nair", "S. Iyer", "K. Rao", "P. Sharma",
    "L. Devi", "V. Verma", "N. Gupta", "T. Menon", "B. Das", "C. Roy",
    "D. Singh", "E. Khan", "F. Ali", "G. Joshi", "H. Kulkarni", "J. Bose",
    "O. Pillai", "Q. Mehta", "U. Bhat", "W. Reddy", "Y. Jain", "Z. Kapoor",
]


def main() -> None:
    cfg = load_config()
    os.makedirs(cfg.data_dir, exist_ok=True)
    cmd_path = os.path.join(cfg.data_dir, "fleet_cmd.json")
    stats_path = os.path.join(cfg.data_dir, "fleet_stats.json")
    initial_scenario = os.environ.get("SG_SCENARIO", "calm")

    n_beds = cfg.device_count
    beds = {
        i + 1: {
            "id": i + 1,
            "name": BED_NAMES[i % len(BED_NAMES)],
            "seq": 1,
            "battery": 85 + (i % 15),
            "silent": False,
            "pending_alert_seq": None,
            "last_retry": 0.0,
            "last_hb": 0.0,
        }
        for i in range(n_beds)
    }
    stats = {"scenario": initial_scenario, "sent_alerts": 0, "acked_alerts": 0}
    rng = random.Random(42)
    sock = [None]
    lock = threading.Lock()

    def write_stats() -> None:
        tmp = stats_path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(stats, f)
        for _ in range(5):
            try:
                os.replace(tmp, stats_path)
                break
            except PermissionError:
                time.sleep(0.005)

    def send_frame(f: Frame) -> None:
        with lock:
            s = sock[0]
            if s is None:
                return
            try:
                raw = encode_frame(f)
                if stats["scenario"] == "lossy_link" and rng.random() < 0.2:
                    return  # drop
                s.sendall(raw)
            except OSError:
                sock[0] = None

    def trigger_alert(dev_id: int) -> None:
        b = beds.get(dev_id)
        if not b:
            return
        b["pending_alert_seq"] = b["seq"]
        b["last_retry"] = time.monotonic()
        send_frame(Frame(dev_id, b["seq"], TYPE_ALERT, RISK_HIGH, b["battery"], 0))
        b["seq"] = (b["seq"] + 1) & 0xFFFF
        stats["sent_alerts"] += 1
        write_stats()

    def apply_scenario(name: str) -> None:
        stats["scenario"] = name
        for b in beds.values():
            b["silent"] = False
            b["battery"] = 85 + (b["id"] % 15)
        if name == "single_alert":
            trigger_alert(3)
        elif name == "storm":
            for i in range(1, min(13, n_beds + 1)):
                trigger_alert(i)
        elif name == "silent_device":
            if 5 in beds:
                beds[5]["silent"] = True
        elif name == "low_battery_fault":
            if 4 in beds:
                beds[4]["battery"] = 12
            if 9 in beds:
                send_frame(Frame(9, beds[9]["seq"], TYPE_FAULT, RISK_NORMAL, 75, FLAG_SENSOR_FAULT))
                beds[9]["seq"] += 1
        write_stats()

    def rx_loop() -> None:
        buf = b""
        while True:
            s = sock[0]
            if s is None:
                time.sleep(0.2)
                continue
            try:
                chunk = s.recv(4096)
                if not chunk:
                    sock[0] = None
                    continue
                buf += chunk
                while len(buf) >= FRAME_LEN:
                    f, consumed = decode_frame(buf)
                    buf = buf[consumed:]
                    if f and f.ftype == TYPE_ACK_ALERT:
                        b = beds.get(f.device_id)
                        if b and b["pending_alert_seq"] is not None:
                            b["pending_alert_seq"] = None
                            stats["acked_alerts"] += 1
                            write_stats()
            except OSError:
                sock[0] = None

    threading.Thread(target=rx_loop, daemon=True).start()
    write_stats()
    scenario_applied = False

    while True:
        if sock[0] is None:
            try:
                s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                s.settimeout(1.0)
                s.connect(("127.0.0.1", cfg.sgradio_port))
                s.settimeout(None)
                sock[0] = s
                if not scenario_applied:
                    scenario_applied = True
                    time.sleep(0.3)
                    apply_scenario(initial_scenario)
            except OSError:
                time.sleep(0.3)
                continue

        if os.path.exists(cmd_path):
            try:
                with open(cmd_path, "r", encoding="utf-8") as f:
                    cmd = json.load(f)
                os.remove(cmd_path)
                if cmd.get("action") == "scenario":
                    apply_scenario(cmd.get("name", "calm"))
                elif cmd.get("action") == "trigger_alert":
                    trigger_alert(int(cmd.get("device_id", 1)))
                elif cmd.get("action") == "hw_button":
                    send_frame(Frame(0, 0, TYPE_BRIDGE_BTN_ACK, 0, 100, 0))
                elif cmd.get("action") == "hw_sensor":
                    dev_id = int(cmd.get("device", 1))
                    hw_path = os.path.join(cfg.data_dir, "hw_state.json")
                    hw = load_hw_state(hw_path, cfg)
                    pod = hw["pods"].get(str(dev_id))
                    if pod and dev_id in beds:
                        b = beds[dev_id]
                        b["battery"] = int(pod["battery_pct"])
                        r = compute_risk(pod["pressure_kpa"], pod["temp_c"], cfg)
                        pod["risk"] = r
                        save_hw_state(hw_path, hw)
                        if r == RISK_HIGH:
                            trigger_alert(dev_id)
                        else:
                            send_frame(Frame(dev_id, b["seq"], TYPE_HEARTBEAT, r, b["battery"], 0))
                            b["seq"] = (b["seq"] + 1) & 0xFFFF
                elif cmd.get("action") == "hw_preset":
                    pname = cmd.get("name", "")
                    if pname == "loose_wrap" and 2 in beds:
                        send_frame(Frame(2, beds[2]["seq"], TYPE_FAULT, RISK_NORMAL, beds[2]["battery"], FLAG_LOOSE_WRAP))
                        beds[2]["seq"] = (beds[2]["seq"] + 1) & 0xFFFF
                    elif pname == "unplugged" and 3 in beds:
                        beds[3]["silent"] = True
            except (OSError, json.JSONDecodeError):
                pass

        now = time.monotonic()
        for b in beds.values():
            if b["silent"]:
                continue
            if now - b["last_hb"] >= cfg.heartbeat_interval_s:
                b["last_hb"] = now
                send_frame(Frame(b["id"], b["seq"], TYPE_HEARTBEAT, RISK_NORMAL, b["battery"], 0))
                b["seq"] = (b["seq"] + 1) & 0xFFFF
            if b["pending_alert_seq"] is not None and (now - b["last_retry"] >= 2.0):
                b["last_retry"] = now
                send_frame(Frame(b["id"], b["pending_alert_seq"], TYPE_ALERT, RISK_HIGH, b["battery"], 0))

        time.sleep(0.2)


if __name__ == "__main__":
    main()
