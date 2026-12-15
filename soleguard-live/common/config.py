import json
import os
from dataclasses import dataclass


@dataclass
class Config:
    heartbeat_interval_s: int = 60
    silent_after_missed: int = 3
    lowbatt_pct: int = 20
    alert_ack_timeout_s: int = 60
    escalation_max_levels: int = 3
    alert_cooldown_s: int = 300
    device_count: int = 24
    restart_delay_ms: int = 200
    sgradio_port: int = 9000
    alertd_port: int = 9001
    web_port: int = 8080
    data_dir: str = "./data"
    hw_linked_devices: tuple = (1, 2, 3)
    hw_pressure_warn_kpa: int = 180
    hw_pressure_high_kpa: int = 250
    hw_temp_warn_c: float = 34.0
    hw_temp_high_c: float = 37.5


def load_config(path: str = "config.json") -> Config:
    cfg = Config()
    if os.path.exists(path):
        with open(path, "r", encoding="utf-8") as f:
            raw = json.load(f)
        for k, v in raw.items():
            if hasattr(cfg, k):
                setattr(cfg, k, v)
    if os.environ.get("SG_FAST", "0") == "1":
        cfg.heartbeat_interval_s = 3
        cfg.alert_ack_timeout_s = 8
        cfg.alert_cooldown_s = 15
    for k in ("heartbeat_interval_s", "alert_ack_timeout_s", "alert_cooldown_s",
              "sgradio_port", "alertd_port", "web_port", "device_count"):
        env_val = os.environ.get(f"SG_{k.upper()}")
        if env_val is not None:
            setattr(cfg, k, int(env_val))
    if os.environ.get("SG_DATA_DIR"):
        cfg.data_dir = os.environ["SG_DATA_DIR"]
    return cfg
