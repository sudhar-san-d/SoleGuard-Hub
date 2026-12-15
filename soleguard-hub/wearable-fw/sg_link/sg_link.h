#ifndef SG_LINK_H
#define SG_LINK_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef SG_LINK_HEARTBEAT_INTERVAL_MS
#define SG_LINK_HEARTBEAT_INTERVAL_MS 15000u
#endif

#ifndef SG_LINK_ACK_WINDOW_MS
#define SG_LINK_ACK_WINDOW_MS 200u
#endif

typedef void (*sg_link_rx_cb_t)(uint8_t type, uint16_t seq, uint8_t risk, uint8_t flags);

struct sg_link_config {
    uint16_t        device_id;
    uint8_t         bridge_mac[6];
    uint32_t        heartbeat_interval_ms;
    sg_link_rx_cb_t rx_cb;
};

void sg_link_init(const struct sg_link_config *cfg);
void sg_link_send_alert(uint8_t risk);
void sg_link_send_fault(uint8_t flags);
void sg_link_send_review(void);
void sg_link_set_battery(uint8_t battery_pct);
void sg_link_tick(uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* SG_LINK_H */
