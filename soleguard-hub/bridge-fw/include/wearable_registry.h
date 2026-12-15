#ifndef WEARABLE_REGISTRY_H
#define WEARABLE_REGISTRY_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define SG_MAX_WEARABLES 16

struct wearable_entry {
    uint16_t device_id;
    uint8_t  mac[6];
    bool     valid;
};

/*
 * Static table of pre-provisioned wearables.
 * Add known (device_id, MAC) pairs here; unknown devices are also
 * auto-learned on first valid ESP-NOW frame.
 */
static const struct wearable_entry k_static_wearables[] = {
    /* Example: { 1, {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}, true }, */
};

static struct wearable_entry g_wearables[SG_MAX_WEARABLES];

static inline void wearable_registry_init(void) {
    memset(g_wearables, 0, sizeof(g_wearables));
    size_t n = sizeof(k_static_wearables) / sizeof(k_static_wearables[0]);
    for (size_t i = 0; i < n && i < SG_MAX_WEARABLES; ++i) {
        if (k_static_wearables[i].valid) {
            g_wearables[i] = k_static_wearables[i];
        }
    }
}

static inline void wearable_registry_learn(uint16_t device_id, const uint8_t mac[6]) {
    if (device_id == 0 || mac == NULL) {
        return;
    }
    int free_idx = -1;
    for (int i = 0; i < SG_MAX_WEARABLES; ++i) {
        if (g_wearables[i].valid && g_wearables[i].device_id == device_id) {
            memcpy(g_wearables[i].mac, mac, 6);
            return;
        }
        if (!g_wearables[i].valid && free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        g_wearables[free_idx].device_id = device_id;
        memcpy(g_wearables[free_idx].mac, mac, 6);
        g_wearables[free_idx].valid = true;
    }
}

static inline bool wearable_registry_lookup(uint16_t device_id, uint8_t mac_out[6]) {
    if (device_id == 0 || mac_out == NULL) {
        return false;
    }
    for (int i = 0; i < SG_MAX_WEARABLES; ++i) {
        if (g_wearables[i].valid && g_wearables[i].device_id == device_id) {
            memcpy(mac_out, g_wearables[i].mac, 6);
            return true;
        }
    }
    return false;
}

#endif /* WEARABLE_REGISTRY_H */
