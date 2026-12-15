import json
import os
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from common.config import load_config
from common.core import JRN_ALERT
from common.journal import replay_journal
from processes.hw_model import CONNECTIONS, PARTS, compute_risk, export_diagram, load_hw_state, save_hw_state

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CFG = load_config()

JRN_TYPE_NAMES = {
    1: "ALERT",
    2: "ACK",
    3: "ESCALATE",
    4: "SILENT",
    5: "RECOVER",
    6: "LOWBATT",
    7: "FAULT",
}


def read_json(path: str, default: dict) -> dict:
    if not os.path.exists(path):
        return default
    try:
        with open(path, "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, json.JSONDecodeError):
        return default


def write_cmd(path: str, payload: dict) -> None:
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(payload, f)
    for _ in range(5):
        try:
            os.replace(tmp, path)
            break
        except PermissionError:
            time.sleep(0.005)


def build_hw_state() -> dict:
    d = CFG.data_dir
    hw = load_hw_state(os.path.join(d, "hw_state.json"), CFG)
    health = read_json(os.path.join(d, "proc_health.json"), {"processes": {}, "stress_on": False})
    return {
        "hw": hw,
        "processes": health.get("processes", {}),
        "parts": PARTS,
        "connections": CONNECTIONS,
    }


def build_state() -> dict:
    d = CFG.data_dir
    status = read_json(os.path.join(d, "status.json"), {"hub_state": "DEGRADED", "devices": {}, "latencies_ms": []})
    health = read_json(os.path.join(d, "proc_health.json"), {"processes": {}, "stress_on": False})
    fleet = read_json(os.path.join(d, "fleet_stats.json"), {"scenario": "calm", "sent_alerts": 0, "acked_alerts": 0})

    events = []
    ev_path = os.path.join(d, "events.log")
    if os.path.exists(ev_path):
        try:
            with open(ev_path, "r", encoding="utf-8") as f:
                lines = f.readlines()[-30:]
            for ln in reversed(lines):
                try:
                    events.append(json.loads(ln))
                except json.JSONDecodeError:
                    pass
        except OSError:
            pass

    devs = {}
    recs, corrupt = replay_journal(os.path.join(d, "journal.bin"), devs)
    jrn_alerts = sum(1 for r in recs if r.rtype == JRN_ALERT)
    jrn_tail = [
        {"type": JRN_TYPE_NAMES.get(r.rtype, str(r.rtype)), "device_id": r.device_id, "seq": r.seq, "esc": r.esc_level, "ts_ms": r.timestamp_ms}
        for r in recs[-12:]
    ]

    sent = fleet.get("sent_alerts", 0)
    delivered = fleet.get("acked_alerts", 0)
    lost = max(0, sent - jrn_alerts)
    rec_info = dict(health.get("last_recovery") or {})
    if rec_info:
        rec_info["replayed_count"] = sum(
            1 for d in status.get("devices", {}).values() if d.get("replayed")
        )

    return {
        "scenario": fleet.get("scenario", "calm"),
        "hub_state": status.get("hub_state", "DEGRADED"),
        "counters": {"sent": sent, "journaled": jrn_alerts, "delivered": delivered, "lost": lost},
        "last_recovery": rec_info,
        "status": status,
        "health": health,
        "fleet": fleet,
        "events": events,
        "journal_tail": list(reversed(jrn_tail)),
        "journal_alerts": jrn_alerts,
        "corrupt_records": corrupt,
    }


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt: str, *args) -> None:
        return

    def send_json(self, code: int, obj: dict) -> None:
        body = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self) -> None:
        if self.path == "/" or self.path.startswith("/?"):
            html_path = os.path.join(ROOT_DIR, "web", "index.html")
            if not os.path.exists(html_path):
                self.send_response(404)
                self.end_headers()
                return
            with open(html_path, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/api/state":
            self.send_json(200, build_state())
        elif self.path == "/api/hw":
            self.send_json(200, build_hw_state())
        elif self.path == "/api/hw/diagram":
            self.send_json(200, export_diagram())
        elif self.path.startswith("/api/hw/uart"):
            since = 0
            if "since=" in self.path:
                try:
                    since = int(self.path.split("since=")[1].split("&")[0])
                except ValueError:
                    since = 0
            hw = load_hw_state(os.path.join(CFG.data_dir, "hw_state.json"), CFG)
            frames = [fr for fr in hw.get("uart_ring", []) if fr.get("id", 0) > since]
            self.send_json(200, {"frames": frames})
        elif self.path == "/api/verify":
            st = build_state()
            sent = st["fleet"].get("sent_alerts", 0)
            jrn = st["journal_alerts"]
            lost = max(0, sent - jrn)
            self.send_json(200, {"pass": lost == 0, "sent": sent, "journaled": jrn, "lost": lost})
        elif self.path == "/api/events":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            try:
                while True:
                    payload = json.dumps(build_state())
                    self.wfile.write(f"data: {payload}\n\n".encode("utf-8"))
                    hw_payload = json.dumps(build_hw_state())
                    self.wfile.write(f"event: hw\ndata: {hw_payload}\n\n".encode("utf-8"))
                    self.wfile.flush()
                    time.sleep(0.5)
            except (OSError, BrokenPipeError):
                pass
        elif self.path == "/api/hw/sensor":
            dev_id = int(body.get("device", 1))
            field = body.get("field", "")
            val = body.get("value", 0)
            hw_path = os.path.join(d, "hw_state.json")
            hw = load_hw_state(hw_path, CFG)
            pod = hw["pods"].get(str(dev_id))
            if pod:
                if field.startswith("pressure_"):
                    idx = int(field.split("_")[1])
                    pod["pressure_kpa"][idx] = float(val)
                elif field == "temp_c":
                    pod["temp_c"] = float(val)
                elif field == "battery_pct":
                    pod["battery_pct"] = int(val)
                pod["risk"] = compute_risk(pod["pressure_kpa"], pod["temp_c"], CFG)
                save_hw_state(hw_path, hw)
            write_cmd(os.path.join(d, "fleet_cmd.json"), {"action": "hw_sensor", "device": dev_id})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/hw/button":
            write_cmd(os.path.join(d, "fleet_cmd.json"), {"action": "hw_button"})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/hw/preset":
            write_cmd(os.path.join(d, "fleet_cmd.json"), {"action": "hw_preset", "name": body.get("name", "")})
            self.send_json(200, {"ok": True})
        else:
            self.send_response(404)
            self.end_headers()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length > 0 else b"{}"
        try:
            body = json.loads(raw.decode("utf-8"))
        except json.JSONDecodeError:
            body = {}

        d = CFG.data_dir
        if self.path == "/api/scenario":
            write_cmd(os.path.join(d, "sup_cmd.json"), {"action": "scenario_reset", "name": body.get("name", "calm")})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/trigger":
            write_cmd(os.path.join(d, "fleet_cmd.json"), {"action": "trigger_alert", "device_id": body.get("device_id", 1)})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/ack":
            write_cmd(os.path.join(d, "ack_cmd.json"), {"device_id": body.get("device_id", 0)})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/kill":
            target = body.get("target", "")
            if target in ("stress_on", "stress_off", "reset"):
                write_cmd(os.path.join(d, "sup_cmd.json"), {"action": target})
            else:
                write_cmd(os.path.join(d, "sup_cmd.json"), {"action": "kill", "target": target})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/hw/sensor":
            dev_id = int(body.get("device", 1))
            field = body.get("field", "")
            val = body.get("value", 0)
            hw_path = os.path.join(d, "hw_state.json")
            hw = load_hw_state(hw_path, CFG)
            pod = hw["pods"].get(str(dev_id))
            if pod:
                if field.startswith("pressure_"):
                    idx = int(field.split("_")[1])
                    pod["pressure_kpa"][idx] = float(val)
                elif field == "temp_c":
                    pod["temp_c"] = float(val)
                elif field == "battery_pct":
                    pod["battery_pct"] = int(val)
                pod["risk"] = compute_risk(pod["pressure_kpa"], pod["temp_c"], CFG)
                save_hw_state(hw_path, hw)
            write_cmd(os.path.join(d, "fleet_cmd.json"), {"action": "hw_sensor", "device": dev_id})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/hw/button":
            write_cmd(os.path.join(d, "fleet_cmd.json"), {"action": "hw_button"})
            self.send_json(200, {"ok": True})
        elif self.path == "/api/hw/preset":
            write_cmd(os.path.join(d, "fleet_cmd.json"), {"action": "hw_preset", "name": body.get("name", "")})
            self.send_json(200, {"ok": True})
        else:
            self.send_response(404)
            self.end_headers()


def main() -> None:
    srv = ThreadingHTTPServer(("127.0.0.1", CFG.web_port), Handler)
    srv.serve_forever()


if __name__ == "__main__":
    main()
