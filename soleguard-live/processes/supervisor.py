import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from common.config import load_config


class ManagedProc:
    def __init__(self, name: str, script: str, critical: bool, qnx_role: str) -> None:
        self.name = name
        self.script = script
        self.critical = critical
        self.qnx_role = qnx_role
        self.proc = None
        self.restarts = 0
        self.start_time = 0.0
        self.died_time = 0.0
        self.last_recovery_ms = 0
        self.restarting = False
        self.restart_history = []


def spawn_proc(mp: ManagedProc, root_dir: str, env: dict) -> None:
    mp.proc = subprocess.Popen([sys.executable, os.path.join(root_dir, mp.script)], env=env)
    mp.start_time = time.monotonic()
    if mp.died_time > 0:
        mp.last_recovery_ms = int((mp.start_time - mp.died_time) * 1000)
        mp.restart_history.append({"ts": time.strftime("%H:%M:%S"), "restart_ms": mp.last_recovery_ms})
        mp.restart_history = mp.restart_history[-20:]
    mp.restarting = False


def write_health(path: str, procs: list, stress_on: bool, last_recovery: dict) -> None:
    now = time.monotonic()
    data = {
        "supervisor_pid": os.getpid(),
        "stress_on": stress_on,
        "last_recovery": last_recovery,
        "processes": {
            p.name: {
                "name": p.name,
                "pid": p.proc.pid if p.proc and p.proc.poll() is None else None,
                "alive": p.proc is not None and p.proc.poll() is None,
                "restarting": p.restarting,
                "restarts": p.restarts,
                "uptime_s": round(now - p.start_time, 1) if (p.proc and p.proc.poll() is None) else 0.0,
                "last_recovery_ms": p.last_recovery_ms,
                "restart_history": p.restart_history,
                "critical": p.critical,
                "qnx_role": p.qnx_role,
            }
            for p in procs
        },
    }
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f)
    for _ in range(5):
        try:
            os.replace(tmp, path)
            break
        except (PermissionError, FileNotFoundError):
            time.sleep(0.005)


def run_supervisor(headless: bool = False, scenario: str = "calm", duration_s: float = 0.0) -> dict:
    cfg = load_config()
    root_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    os.makedirs(cfg.data_dir, exist_ok=True)
    health_path = os.path.join(cfg.data_dir, "proc_health.json")
    sup_cmd_path = os.path.join(cfg.data_dir, "sup_cmd.json")

    env = os.environ.copy()
    env.setdefault("SG_FAST", "1")
    env["SG_SCENARIO"] = scenario

    managed = [
        ManagedProc("sgradio", "processes/sgradio.py", True, "On QNX 8.0: /dev/soleguard resource manager"),
        ManagedProc("alertd", "processes/alertd.py", True, "On QNX 8.0: critical SCHED_FIFO alert daemon"),
        ManagedProc("uilog", "processes/uilog.py", False, "On QNX 8.0: non-critical SCHED_RR logger"),
        ManagedProc("fleet", "processes/fleet.py", False, "On QNX 8.0: ESP-NOW/UART wearable fleet"),
    ]
    if not headless:
        managed.append(ManagedProc("webserver", "processes/webserver.py", False, "On QNX 8.0: low-priority HTTP/UI server"))

    for mp in managed:
        spawn_proc(mp, root_dir, env)
        time.sleep(0.05)

    stress_proc = None
    last_recovery = {}
    t_start = time.monotonic()

    try:
        while True:
            now = time.monotonic()
            for mp in managed:
                if mp.proc is not None and mp.proc.poll() is not None:
                    if not mp.restarting:
                        mp.restarting = True
                        mp.died_time = now
                        mp.restarts += 1
                    elif (now - mp.died_time) * 1000 >= cfg.restart_delay_ms:
                        spawn_proc(mp, root_dir, env)
                        last_recovery = {"proc": mp.name, "restart_ms": mp.last_recovery_ms}

            if os.path.exists(sup_cmd_path):
                try:
                    with open(sup_cmd_path, "r", encoding="utf-8") as f:
                        cmd = json.load(f)
                    os.remove(sup_cmd_path)
                    act = cmd.get("action")
                    if act == "kill":
                        target = cmd.get("target")
                        for mp in managed:
                            if mp.name == target and mp.proc and mp.proc.poll() is None:
                                mp.proc.terminate()
                    elif act == "stress_on" and stress_proc is None:
                        stress_proc = subprocess.Popen([sys.executable, os.path.join(root_dir, "processes/stress.py")], env=env)
                    elif act == "stress_off" and stress_proc is not None:
                        stress_proc.terminate()
                        stress_proc = None
                    elif act == "reset":
                        for fname in ("journal.bin", "status.json", "events.log", "ward_human.log", "fleet_stats.json"):
                            p = os.path.join(cfg.data_dir, fname)
                            if os.path.exists(p):
                                os.remove(p)
                        for mp in managed:
                            if mp.name in ("alertd", "fleet") and mp.proc and mp.proc.poll() is None:
                                mp.proc.terminate()
                    elif act == "scenario_reset":
                        env["SG_SCENARIO"] = cmd.get("name", "calm")
                        for fname in ("journal.bin", "status.json", "events.log", "ward_human.log", "fleet_stats.json"):
                            p = os.path.join(cfg.data_dir, fname)
                            if os.path.exists(p):
                                os.remove(p)
                        for mp in managed:
                            if mp.name in ("alertd", "fleet") and mp.proc and mp.proc.poll() is None:
                                mp.proc.terminate()
                except (OSError, json.JSONDecodeError):
                    pass

            write_health(health_path, managed, stress_proc is not None and stress_proc.poll() is None, last_recovery)

            if duration_s > 0 and (now - t_start) >= duration_s:
                break
            time.sleep(0.15)
    except KeyboardInterrupt:
        pass
    finally:
        if stress_proc is not None:
            stress_proc.terminate()
        for mp in managed:
            if mp.proc and mp.proc.poll() is None:
                mp.proc.terminate()
        for mp in managed:
            if mp.proc:
                try:
                    mp.proc.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    mp.proc.kill()

    status_path = os.path.join(cfg.data_dir, "status.json")
    if os.path.exists(status_path):
        with open(status_path, "r", encoding="utf-8") as f:
            return json.load(f)
    return {}
