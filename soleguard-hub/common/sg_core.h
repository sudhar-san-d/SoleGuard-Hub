#ifndef SG_CORE_H
#define SG_CORE_H

#include "sg_proto.h"
#include "sg_conf.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum sg_link_state {
    SG_LINK_OK = 0,
    SG_LINK_SILENT = 1
};

enum sg_alert_state {
    SG_ALERT_IDLE = 0,
    SG_ALERT_ALERTING = 1,
    SG_ALERT_ACKED = 2
};

enum sg_hub_state {
    SG_HUB_OK = 0,
    SG_HUB_DEGRADED = 1
};

/* Device status flags */
#define SG_DEV_FLAG_LOWBATT  (1u << 0)
#define SG_DEV_FLAG_FAULT    (1u << 1)
#define SG_DEV_FLAG_UNACKED  (1u << 2)

/* Action bitmask returned by sg_core_on_event / sg_core_tick */
#define SG_ACT_NONE          0u
#define SG_ACT_JOURNAL       (1u << 0)
#define SG_ACT_ACK_WEARABLE  (1u << 1)
#define SG_ACT_BUZZ          (1u << 2)
#define SG_ACT_STATUS        (1u << 3)

struct sg_actions {
    uint32_t mask;
    uint8_t  buzz_level;      /* 0 = stop, 1..3 = alert esc, 4 = silent warning */
    uint8_t  journal_type;    /* SG_JRN_* */
    uint16_t ack_device_id;
    uint16_t ack_seq;
};

struct sg_device {
    uint16_t            device_id;
    uint8_t             active;
    enum sg_link_state  link_state;
    enum sg_alert_state alert_state;
    uint8_t             esc_level;
    uint8_t             last_risk;
    uint8_t             battery;
    uint8_t             dev_flags;
    uint16_t            last_alert_seq;
    uint8_t             has_last_alert_seq;
    uint64_t            last_rx_ms;
    uint64_t            alert_start_ms;
    uint64_t            last_esc_ms;
    uint64_t            acked_ms;
    struct sg_seq_tracker seq_trk;
};

void sg_device_init(struct sg_device *dev, uint16_t device_id, uint64_t now_ms);

struct sg_actions sg_core_on_event(
    struct sg_device *dev,
    const struct sg_event *ev,
    const struct sg_config *cfg);

struct sg_actions sg_core_on_ack(
    struct sg_device *dev,
    uint64_t now_ms);

struct sg_actions sg_core_tick(
    struct sg_device *dev,
    uint64_t now_ms,
    enum sg_hub_state hub_state,
    const struct sg_config *cfg);

#ifdef __cplusplus
}
#endif

#endif /* SG_CORE_H */
