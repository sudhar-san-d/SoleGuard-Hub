import json
import os
import time
from typing import Any, Dict, List

from common.config import Config

PI_PINS = {
    "1": "3V3",
    "6": "GND",
    "8": "GPIO14_TXD",
    "10": "GPIO15_RXD",
}

PARTS = [
    {"id": "pi4", "type": "raspberry-pi-4", "label": "Raspberry Pi 4 - intended QNX 8.0 hub target (simulated)",
     "pins": ["1", "6", "8", "10"]},
    {"id": "esp_bridge", "type": "esp32-bridge", "label": "ESP32 Bridge (ESP-NOW <-> UART)",
     "pins": ["3V3", "GND", "RX", "TX", "GPIO4_BUZZ", "GPIO5_LED", "GPIO18_BTN"]},
    {"id": "buzzer", "type": "piezo-buzzer", "label": "Active Buzzer", "pins": ["SIG", "GND"]},
    {"id": "rgb_led", "type": "rgb-led", "label": "Status RGB LED", "pins": ["IN", "GND"]},
    {"id": "ack_btn", "type": "pushbutton", "label": "Staff ACK Button", "pins": ["SIG", "GND"]},
    {"id": "pod1", "type": "wearable-pod", "label": "Pod 1 (Bed 01)", "pins": ["ESPNOW"]},
    {"id": "pod2", "type": "wearable-pod", "label": "Pod 2 (Bed 02)", "pins": ["ESPNOW"]},
    {"id": "pod3", "type": "wearable-pod", "label": "Pod 3 (Bed 03)", "pins": ["ESPNOW"]},
]

CONNECTIONS = [
    {"from": "pi4:8", "to": "esp_bridge:RX", "color": "#4DA3FF", "label": "UART TX->RX (3.3V, design)"},
    {"from": "esp_bridge:TX", "to": "pi4:10", "color": "#3DD68C", "label": "UART TX->RX (3.3V, design)"},
    {"from": "pi4:6", "to": "esp_bridge:GND", "color": "#5B6B7D", "label": "GND (design)"},
    {"from": "pi4:1", "to": "esp_bridge:3V3", "color": "#FF5C5C", "label": "3V3 (design)"},
    {"from": "esp_bridge:GPIO4_BUZZ", "to": "buzzer:SIG", "color": "#F5B53D", "label": "BUZZ (design)"},
    {"from": "esp_bridge:GPIO5_LED", "to": "rgb_led:IN", "color": "#4DA3FF", "label": "LED (design)"},
    {"from": "ack_btn:SIG", "to": "esp_bridge:GPIO18_BTN", "color": "#3DD68C", "label": "BTN_ACK (design)"},
]


def compute_risk(pressure_kpa: List[float], temp_c: float, cfg: Config) -> int:
    """Threshold stub (real firmware: Random Forest)."""
    max_p = max(pressure_kpa) if pressure_kpa else 0.0
    if max_p >= cfg.hw_pressure_high_kpa or temp_c >= cfg.hw_temp_high_c:
        return 3
    if max_p >= cfg.hw_pressure_warn_kpa:
        return 2
    if temp_c >= cfg.hw_temp_warn_c:
        return 1
    return 0


def default_hw_state(cfg: Config) -> Dict[str, Any]:
    pods = {}
    for dev_id in cfg.hw_linked_devices:
        pods[str(dev_id)] = {
            "device_id": dev_id,
            "pressure_kpa": [65, 55, 60],
            "temp_c": 31.5,
            "battery_pct": 92,
            "risk": 0,
        }
    return {
        "pods": pods,
        "bridge": {
            "buzzer_on": False,
            "buzzer_level": 0,
            "led_color": "green",
            "btn_pressed": False,
        },
        "pi": {
            "uart_rx_count": 0,
            "uart_tx_count": 0,
            "activity_led": True,
        },
        "uart_ring": [],
        "next_frame_id": 1,
    }


def load_hw_state(path: str, cfg: Config) -> Dict[str, Any]:
    if not os.path.exists(path):
        return default_hw_state(cfg)
    try:
        with open(path, "r", encoding="utf-8") as f:
            return json.load(f)
    except (OSError, json.JSONDecodeError):
        return default_hw_state(cfg)


def save_hw_state(path: str, state: Dict[str, Any]) -> None:
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(state, f)
    for _ in range(5):
        try:
            os.replace(tmp, path)
            break
        except PermissionError:
            time.sleep(0.005)


def append_uart_frame(
    state: Dict[str, Any],
    direction: str,
    ftype: int,
    device_id: int,
    seq: int,
    risk: int,
    battery: int,
    flags: int,
    raw_hex: str,
    crc_ok: bool = True,
) -> None:
    fid = state.get("next_frame_id", 1)
    state["next_frame_id"] = fid + 1
    ring = state.setdefault("uart_ring", [])
    ring.append({
        "id": fid,
        "dir": direction,
        "ftype": ftype,
        "device_id": device_id,
        "seq": seq,
        "risk": risk,
        "battery": battery,
        "flags": flags,
        "crc_ok": crc_ok,
        "hex": raw_hex,
        "ts_ms": int(time.monotonic() * 1000),
    })
    if len(ring) > 300:
        del ring[:-300]
    if direction == "RX":
        state["pi"]["uart_rx_count"] = state["pi"].get("uart_rx_count", 0) + 1
    else:
        state["pi"]["uart_tx_count"] = state["pi"].get("uart_tx_count", 0) + 1


def export_diagram() -> Dict[str, Any]:
    return {
        "version": 1,
        "author": "SoleGuard Hub Live (virtual hardware model, not Wokwi)",
        "parts": PARTS,
        "connections": CONNECTIONS,
    }
