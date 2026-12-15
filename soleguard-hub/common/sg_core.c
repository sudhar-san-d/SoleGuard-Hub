#include "sg_core.h"
#include "sg_journal.h"
#include <string.h>

void sg_device_init(struct sg_device *dev, uint16_t device_id, uint64_t now_ms) {
    memset(dev, 0, sizeof(*dev));
    dev->device_id = device_id;
    dev->active = 1;
    dev->link_state = SG_LINK_OK;
    dev->alert_state = SG_ALERT_IDLE;
    dev->last_rx_ms = now_ms;
    dev->battery = 100;
}

static void update_health_flags(struct sg_device *dev, const struct sg_frame *f,
                                const struct sg_config *cfg, struct sg_actions *act) {
    dev->battery = f->battery;
    dev->last_risk = f->risk;

    if (f->battery <= cfg->lowbatt_pct || (f->flags & SG_FLAG_LOW_BATT)) {
        if (!(dev->dev_flags & SG_DEV_FLAG_LOWBATT)) {
            dev->dev_flags |= SG_DEV_FLAG_LOWBATT;
            act->mask |= SG_ACT_JOURNAL | SG_ACT_STATUS;
            act->journal_type = SG_JRN_LOWBATT;
        }
    } else {
        dev->dev_flags &= (uint8_t)~SG_DEV_FLAG_LOWBATT;
    }

    if (f->type == SG_TYPE_FAULT || (f->flags & (SG_FLAG_SENSOR_FAULT | SG_FLAG_LOOSE_WRAP))) {
        if (!(dev->dev_flags & SG_DEV_FLAG_FAULT)) {
            dev->dev_flags |= SG_DEV_FLAG_FAULT;
            act->mask |= SG_ACT_JOURNAL | SG_ACT_STATUS;
            act->journal_type = SG_JRN_FAULT;
        }
    }
}

struct sg_actions sg_core_on_event(
    struct sg_device *dev,
    const struct sg_event *ev,
    const struct sg_config *cfg) {

    struct sg_actions act;
    memset(&act, 0, sizeof(act));

    const struct sg_frame *f = &ev->frame;
    uint64_t now_ms = ev->rx_time_ms;

    if (!dev->active) {
        sg_device_init(dev, f->device_id, now_ms);
    }

    dev->last_rx_ms = now_ms;
    if (dev->link_state == SG_LINK_SILENT) {
        dev->link_state = SG_LINK_OK;
        act.mask |= SG_ACT_JOURNAL | SG_ACT_STATUS;
        act.journal_type = SG_JRN_RECOVER;
    }

    update_health_flags(dev, f, cfg, &act);

    if (f->type == SG_TYPE_ALERT && f->risk == SG_RISK_HIGH) {
        uint64_t cooldown_ms = (uint64_t)cfg->alert_cooldown_s * 1000ull;
        int is_dup_seq = (dev->has_last_alert_seq && dev->last_alert_seq == f->seq);
        int in_cooldown = (dev->alert_state == SG_ALERT_ACKED &&
                           (now_ms - dev->acked_ms) < cooldown_ms);

        /* Always ACK the wearable so its retry stops */
        act.mask |= SG_ACT_ACK_WEARABLE;
        act.ack_device_id = f->device_id;
        act.ack_seq = f->seq;

        if (dev->alert_state == SG_ALERT_IDLE && !is_dup_seq && !in_cooldown) {
            dev->alert_state = SG_ALERT_ALERTING;
            dev->esc_level = 1;
            dev->alert_start_ms = now_ms;
            dev->last_esc_ms = now_ms;
            dev->last_alert_seq = f->seq;
            dev->has_last_alert_seq = 1;
            dev->dev_flags &= (uint8_t)~SG_DEV_FLAG_UNACKED;

            act.mask |= SG_ACT_JOURNAL | SG_ACT_BUZZ | SG_ACT_STATUS;
            act.buzz_level = 1;
            act.journal_type = SG_JRN_ALERT;
        }
    } else if (f->type == SG_TYPE_HEARTBEAT) {
        if (dev->alert_state == SG_ALERT_ACKED && f->risk < SG_RISK_HIGH) {
            dev->alert_state = SG_ALERT_IDLE;
            dev->esc_level = 0;
            act.mask |= SG_ACT_STATUS;
        }
    }

    return act;
}

struct sg_actions sg_core_on_ack(struct sg_device *dev, uint64_t now_ms) {
    struct sg_actions act;
    memset(&act, 0, sizeof(act));

    if (!dev->active || dev->alert_state != SG_ALERT_ALERTING) {
        return act;
    }

    dev->alert_state = SG_ALERT_ACKED;
    dev->acked_ms = now_ms;
    dev->esc_level = 0;
    dev->dev_flags &= (uint8_t)~SG_DEV_FLAG_UNACKED;

    act.mask = SG_ACT_JOURNAL | SG_ACT_BUZZ | SG_ACT_STATUS;
    act.buzz_level = 0;
    act.journal_type = SG_JRN_ACK;
    return act;
}

struct sg_actions sg_core_tick(
    struct sg_device *dev,
    uint64_t now_ms,
    enum sg_hub_state hub_state,
    const struct sg_config *cfg) {

    struct sg_actions act;
    memset(&act, 0, sizeof(act));

    if (!dev->active) {
        return act;
    }

    /* Freeze liveness timers when hub radio is DEGRADED */
    if (hub_state == SG_HUB_OK && dev->link_state == SG_LINK_OK) {
        uint64_t silent_ms = (uint64_t)cfg->heartbeat_interval_s *
                             (uint64_t)cfg->silent_after_missed * 1000ull;
        if (now_ms >= dev->last_rx_ms && (now_ms - dev->last_rx_ms) >= silent_ms) {
            dev->link_state = SG_LINK_SILENT;
            act.mask |= SG_ACT_JOURNAL | SG_ACT_BUZZ | SG_ACT_STATUS;
            act.buzz_level = 4;
            act.journal_type = SG_JRN_SILENT;
        }
    }

    if (dev->alert_state == SG_ALERT_ALERTING) {
        uint64_t esc_ms = (uint64_t)cfg->alert_ack_timeout_s * 1000ull;
        if (now_ms >= dev->last_esc_ms && (now_ms - dev->last_esc_ms) >= esc_ms) {
            dev->last_esc_ms = now_ms;
            if (dev->esc_level < cfg->escalation_max_levels) {
                dev->esc_level++;
            } else {
                dev->dev_flags |= SG_DEV_FLAG_UNACKED;
            }
            act.mask |= SG_ACT_JOURNAL | SG_ACT_BUZZ | SG_ACT_STATUS;
            act.buzz_level = dev->esc_level;
            act.journal_type = SG_JRN_ESCALATE;
        }
    } else if (dev->alert_state == SG_ALERT_ACKED) {
        uint64_t cooldown_ms = (uint64_t)cfg->alert_cooldown_s * 1000ull;
        if (now_ms >= dev->acked_ms && (now_ms - dev->acked_ms) >= cooldown_ms) {
            dev->alert_state = SG_ALERT_IDLE;
            dev->esc_level = 0;
            act.mask |= SG_ACT_STATUS;
        }
    }

    return act;
}
