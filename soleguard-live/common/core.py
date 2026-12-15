from dataclasses import dataclass, field
from typing import Optional
from common.config import Config
from common.protocol import (
    Frame,
    FLAG_LOW_BATT,
    FLAG_SENSOR_FAULT,
    FLAG_LOOSE_WRAP,
    RISK_HIGH,
    TYPE_ALERT,
    TYPE_FAULT,
    TYPE_HEARTBEAT,
)

LINK_OK = "OK"
LINK_SILENT = "SILENT"

ALERT_IDLE = "IDLE"
ALERT_ALERTING = "ALERTING"
ALERT_ACKED = "ACKED"

HUB_OK = "NORMAL"
HUB_DEGRADED = "DEGRADED"

JRN_ALERT = 1
JRN_ACK = 2
JRN_ESCALATE = 3
JRN_SILENT = 4
JRN_RECOVER = 5
JRN_LOWBATT = 6
JRN_FAULT = 7


@dataclass
class Actions:
    journal_types: list = field(default_factory=list)
    ack_wearable: Optional[tuple] = None  # (device_id, seq)
    buzz_level: Optional[int] = None      # 0=stop, 1..3=esc, 4=silent
    status_changed: bool = False


@dataclass
class DeviceState:
    device_id: int
    active: bool = True
    link_state: str = LINK_OK
    alert_state: str = ALERT_IDLE
    esc_level: int = 0
    last_risk: int = 0
    battery: int = 100
    lowbatt: bool = False
    fault: bool = False
    unacked: bool = False
    last_alert_seq: Optional[int] = None
    last_rx_ms: int = 0
    alert_start_ms: int = 0
    last_esc_ms: int = 0
    acked_ms: int = 0


def on_event(dev: DeviceState, frame: Frame, now_ms: int, cfg: Config) -> Actions:
    act = Actions()
    dev.last_rx_ms = now_ms
    if dev.link_state == LINK_SILENT:
        dev.link_state = LINK_OK
        act.journal_types.append(JRN_RECOVER)
        act.status_changed = True

    dev.battery = frame.battery
    dev.last_risk = frame.risk

    if frame.battery <= cfg.lowbatt_pct or (frame.flags & FLAG_LOW_BATT):
        if not dev.lowbatt:
            dev.lowbatt = True
            act.journal_types.append(JRN_LOWBATT)
            act.status_changed = True
    else:
        if dev.lowbatt:
            dev.lowbatt = False
            act.status_changed = True

    if frame.ftype == TYPE_FAULT or (frame.flags & (FLAG_SENSOR_FAULT | FLAG_LOOSE_WRAP)):
        if not dev.fault:
            dev.fault = True
            act.journal_types.append(JRN_FAULT)
            act.status_changed = True

    if frame.ftype == TYPE_ALERT and frame.risk == RISK_HIGH:
        cooldown_ms = cfg.alert_cooldown_s * 1000
        is_dup = dev.last_alert_seq == frame.seq
        in_cooldown = (dev.alert_state == ALERT_ACKED and (now_ms - dev.acked_ms) < cooldown_ms)
        act.ack_wearable = (frame.device_id, frame.seq)

        if dev.alert_state == ALERT_IDLE and not is_dup and not in_cooldown:
            dev.alert_state = ALERT_ALERTING
            dev.esc_level = 1
            dev.alert_start_ms = now_ms
            dev.last_esc_ms = now_ms
            dev.last_alert_seq = frame.seq
            dev.unacked = False
            act.journal_types.append(JRN_ALERT)
            act.buzz_level = 1
            act.status_changed = True

    elif frame.ftype == TYPE_HEARTBEAT:
        if dev.alert_state == ALERT_ACKED and frame.risk < RISK_HIGH:
            dev.alert_state = ALERT_IDLE
            dev.esc_level = 0
            act.status_changed = True

    return act


def on_ack(dev: DeviceState, now_ms: int) -> Actions:
    act = Actions()
    if dev.alert_state != ALERT_ALERTING:
        return act
    dev.alert_state = ALERT_ACKED
    dev.acked_ms = now_ms
    dev.esc_level = 0
    dev.unacked = False
    act.journal_types.append(JRN_ACK)
    act.buzz_level = 0
    act.status_changed = True
    return act


def tick(dev: DeviceState, now_ms: int, hub_state: str, cfg: Config) -> Actions:
    act = Actions()
    if not dev.active:
        return act

    if hub_state == HUB_OK and dev.link_state == LINK_OK:
        silent_ms = cfg.heartbeat_interval_s * cfg.silent_after_missed * 1000
        if now_ms >= dev.last_rx_ms and (now_ms - dev.last_rx_ms) >= silent_ms:
            dev.link_state = LINK_SILENT
            act.journal_types.append(JRN_SILENT)
            act.buzz_level = 4
            act.status_changed = True

    if dev.alert_state == ALERT_ALERTING:
        esc_ms = cfg.alert_ack_timeout_s * 1000
        if now_ms >= dev.last_esc_ms and (now_ms - dev.last_esc_ms) >= esc_ms:
            dev.last_esc_ms = now_ms
            if dev.esc_level < cfg.escalation_max_levels:
                dev.esc_level += 1
            else:
                dev.unacked = True
            act.journal_types.append(JRN_ESCALATE)
            act.buzz_level = dev.esc_level
            act.status_changed = True
    elif dev.alert_state == ALERT_ACKED:
        cooldown_ms = cfg.alert_cooldown_s * 1000
        if now_ms >= dev.acked_ms and (now_ms - dev.acked_ms) >= cooldown_ms:
            dev.alert_state = ALERT_IDLE
            dev.esc_level = 0
            act.status_changed = True

    return act
