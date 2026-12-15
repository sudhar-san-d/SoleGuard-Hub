import json
import os
import socket
import sys
import time
from collections import deque
from typing import Dict

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from common.config import load_config
from common.core import (
    DeviceState,
    HUB_DEGRADED,
    HUB_OK,
    JRN_ACK,
    JRN_ALERT,
    JRN_ESCALATE,
    JRN_FAULT,
    JRN_LOWBATT,
    JRN_RECOVER,
    JRN_SILENT,
    on_ack,
    on_event,
    tick,
)
from common.journal import append_record, replay_journal
from common.protocol import Frame, TYPE_ACK_ALERT, TYPE_BRIDGE_BTN_ACK, TYPE_CMD_BUZZ, encode_frame
from processes.hw_model import append_uart_frame, load_hw_state, save_hw_state

JRN_NAMES = {
    JRN_ALERT: "ALERT",
    JRN_ACK: "ACK",
    JRN_ESCALATE: "ESCALATE",
    JRN_SILENT: "SILENT",
    JRN_RECOVER: "RECOVER",
    JRN_LOWBATT: "LOWBATT",
    JRN_FAULT: "FAULT",
}


def now_ms() -> int:
    return int(time.monotonic() * 1000)


def write_status(
    path: str,
    hub_state: str,
    devices: Dict[int, DeviceState],
    latencies: deque,
    replayed: int,
    corrupt: int,
) -> None:
    tmp = path + ".tmp"
    t_ms = now_ms()
    payload = {
        "hub_state": hub_state,
        "hub_time_ms": t_ms,
        "wall_time": time.strftime("%H:%M:%S"),
        "replayed_records": replayed,
        "corrupt_tail_records": corrupt,
        "latencies_ms": list(latencies),
        "devices": {
            str(d.device_id): {
                "device_id": d.device_id,
                "link_state": d.link_state,
                "alert_state": d.alert_state,
                "esc_level": d.esc_level,
                "last_risk": d.last_risk,
                "battery": d.battery,
                "lowbatt": d.lowbatt,
                "fault": d.fault,
                "unacked": d.unacked,
                "last_rx_age_s": max(0.0, round((t_ms - d.last_rx_ms) / 1000.0, 1)) if d.last_rx_ms else 0.0,
                "alert_age_s": max(0.0, round((t_ms - d.alert_start_ms) / 1000.0, 1)) if d.alert_state == "ALERTING" else 0.0,
                "replayed": getattr(d, "replayed", False),
            }
            for d in sorted(devices.values(), key=lambda x: x.device_id)
        },
    }
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(payload, f)
    for _ in range(5):
        try:
            os.replace(tmp, path)
            break
        except PermissionError:
            time.sleep(0.005)


def log_event(log_path: str, kind: str, device_id: int, detail: str) -> None:
    entry = {"ts": time.strftime("%H:%M:%S"), "ts_ms": now_ms(), "kind": kind, "device_id": device_id, "detail": detail}
    with open(log_path, "a", encoding="utf-8") as f:
        f.write(json.dumps(entry) + "\n")


def update_hw_bridge(cfg, buzz_level=None, tx_frame=None, rx_frame=None, btn_pressed=None) -> None:
    hw_path = os.path.join(cfg.data_dir, "hw_state.json")
    hw = load_hw_state(hw_path, cfg)
    if buzz_level is not None:
        hw["bridge"]["buzzer_level"] = buzz_level
        hw["bridge"]["buzzer_on"] = buzz_level > 0
        hw["bridge"]["led_color"] = "red" if buzz_level in (1, 2, 3) else ("amber" if buzz_level == 4 else "green")
    if btn_pressed is not None:
        hw["bridge"]["btn_pressed"] = btn_pressed
    if rx_frame is not None:
        append_uart_frame(hw, "RX", rx_frame.ftype, rx_frame.device_id, rx_frame.seq,
                          rx_frame.risk, rx_frame.battery, rx_frame.flags, encode_frame(rx_frame).hex())
    if tx_frame is not None:
        append_uart_frame(hw, "TX", tx_frame.ftype, tx_frame.device_id, tx_frame.seq,
                          tx_frame.risk, tx_frame.battery, tx_frame.flags, encode_frame(tx_frame).hex())
    save_hw_state(hw_path, hw)


def main() -> None:
    cfg = load_config()
    os.makedirs(cfg.data_dir, exist_ok=True)
    jrn_path = os.path.join(cfg.data_dir, "journal.bin")
    status_path = os.path.join(cfg.data_dir, "status.json")
    events_path = os.path.join(cfg.data_dir, "events.log")
    ack_cmd_path = os.path.join(cfg.data_dir, "ack_cmd.json")

    devices: Dict[int, DeviceState] = {}
    recs, corrupt = replay_journal(jrn_path, devices)
    for d in devices.values():
        if d.alert_state == "ALERTING":
            d.replayed = True
    replayed = len(recs)
    latencies: deque = deque(maxlen=200)
    hub_state = HUB_DEGRADED
    write_status(status_path, hub_state, devices, latencies, replayed, corrupt)
    log_event(events_path, "SYSTEM", 0, f"alertd started (replayed={replayed}, corrupt={corrupt})")

    sock = None
    buf = b""
    last_tick = now_ms()
    backoff = 0.2

    while True:
        if sock is None:
            try:
                s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                s.settimeout(0.5)
                s.connect(("127.0.0.1", cfg.alertd_port))
                s.settimeout(0.2)
                sock = s
                hub_state = HUB_OK
                backoff = 0.2
                log_event(events_path, "SYSTEM", 0, "Connected to sgradio (NORMAL)")
                write_status(status_path, hub_state, devices, latencies, replayed, corrupt)
            except OSError:
                hub_state = HUB_DEGRADED
                write_status(status_path, hub_state, devices, latencies, replayed, corrupt)
                time.sleep(backoff)
                backoff = min(2.0, backoff * 1.5)

        if sock is not None:
            try:
                chunk = sock.recv(4096)
                if not chunk:
                    raise OSError("EOF")
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    if not line.strip():
                        continue
                    ev = json.loads(line.decode("utf-8"))
                    dev_id = ev["device_id"]
                    t_ms = now_ms()
                    if ev["ftype"] == TYPE_BRIDGE_BTN_ACK:
                        targets = list(devices.values()) if dev_id == 0 else ([devices[dev_id]] if dev_id in devices else [])
                        for d in targets:
                            act = on_ack(d, t_ms)
                            for jt in act.journal_types:
                                append_record(jrn_path, jt, d.device_id, 0, d.esc_level, t_ms)
                                log_event(events_path, JRN_NAMES.get(jt, "EVENT"), d.device_id, "Bridge ACK")
                            if act.buzz_level is not None:
                                bf = Frame(0, 0, TYPE_CMD_BUZZ, act.buzz_level)
                                sock.sendall(encode_frame(bf))
                                update_hw_bridge(cfg, buzz_level=act.buzz_level, tx_frame=bf, btn_pressed=True)
                        write_status(status_path, hub_state, devices, latencies, replayed, corrupt)
                        continue

                    if dev_id not in devices and len(devices) < 64:
                        devices[dev_id] = DeviceState(device_id=dev_id, last_rx_ms=t_ms)
                    if dev_id in devices:
                        d = devices[dev_id]
                        f = Frame(dev_id, ev["seq"], ev["ftype"], ev["risk"], ev["battery"], ev["flags"])
                        act = on_event(d, f, t_ms, cfg)
                        for jt in act.journal_types:
                            append_record(jrn_path, jt, dev_id, f.seq, d.esc_level, t_ms)
                            log_event(events_path, JRN_NAMES.get(jt, "EVENT"), dev_id, f"risk={f.risk} batt={f.battery}%")
                        if act.ack_wearable is not None:
                            af = Frame(act.ack_wearable[0], act.ack_wearable[1], TYPE_ACK_ALERT)
                            sock.sendall(encode_frame(af))
                            update_hw_bridge(cfg, tx_frame=af, rx_frame=f)
                        if act.buzz_level is not None:
                            bf = Frame(0, 0, TYPE_CMD_BUZZ, act.buzz_level)
                            sock.sendall(encode_frame(bf))
                            update_hw_bridge(cfg, buzz_level=act.buzz_level, tx_frame=bf)
                        if act.ack_wearable is not None or act.buzz_level is not None:
                            latencies.append(round(max(0.01, float(now_ms() - ev["rx_ms"])), 2))
                        if act.status_changed:
                            write_status(status_path, hub_state, devices, latencies, replayed, corrupt)
            except socket.timeout:
                pass
            except OSError:
                try:
                    sock.close()
                except OSError:
                    pass
                sock = None
                hub_state = HUB_DEGRADED
                log_event(events_path, "SYSTEM", 0, "Lost sgradio -> DEGRADED (liveness frozen)")
                write_status(status_path, hub_state, devices, latencies, replayed, corrupt)

        # Check UI ack command file
        if os.path.exists(ack_cmd_path):
            try:
                with open(ack_cmd_path, "r", encoding="utf-8") as f:
                    cmd = json.load(f)
                os.remove(ack_cmd_path)
                target_id = int(cmd.get("device_id", 0))
                t_ms = now_ms()
                targets = list(devices.values()) if target_id == 0 else ([devices[target_id]] if target_id in devices else [])
                for d in targets:
                    act = on_ack(d, t_ms)
                    for jt in act.journal_types:
                        append_record(jrn_path, jt, d.device_id, 0, d.esc_level, t_ms)
                        log_event(events_path, JRN_NAMES.get(jt, "ACK"), d.device_id, "Staff UI ACK")
                    if sock is not None and act.buzz_level is not None:
                        try:
                            sock.sendall(encode_frame(Frame(0, 0, TYPE_CMD_BUZZ, act.buzz_level)))
                        except OSError:
                            pass
                write_status(status_path, hub_state, devices, latencies, replayed, corrupt)
            except (OSError, json.JSONDecodeError):
                pass

        t_ms = now_ms()
        if t_ms - last_tick >= 1000:
            last_tick = t_ms
            changed = False
            for d in devices.values():
                act = tick(d, t_ms, hub_state, cfg)
                for jt in act.journal_types:
                    append_record(jrn_path, jt, d.device_id, 0, d.esc_level, t_ms)
                    log_event(events_path, JRN_NAMES.get(jt, "TICK"), d.device_id, f"esc={d.esc_level}")
                if sock is not None and act.buzz_level is not None:
                    try:
                        sock.sendall(encode_frame(Frame(0, 0, TYPE_CMD_BUZZ, act.buzz_level)))
                    except OSError:
                        pass
                if act.status_changed:
                    changed = True
            if changed or True:
                write_status(status_path, hub_state, devices, latencies, replayed, corrupt)


if __name__ == "__main__":
    main()
