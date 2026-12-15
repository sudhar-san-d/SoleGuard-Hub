#include "sg_link.h"
#include <string.h>

#if !defined(SG_LINK_NOOP)
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#endif

/* Protocol constants (mirrors docs/PROTOCOL.md) */
#define SG_FRAME_LEN       12u
#define SG_START_BYTE      0xA5u
#define SG_PROTO_VERSION   0x01u

#define SG_TYPE_HEARTBEAT  0x01u
#define SG_TYPE_ALERT      0x02u
#define SG_TYPE_FAULT      0x03u
#define SG_TYPE_REVIEW     0x04u
#define SG_TYPE_ACK_ALERT  0x10u

#define SG_FLAG_BTN_REVIEW (1u << 3)

static struct sg_link_config g_cfg;
static uint16_t g_seq            = 0;
static uint8_t  g_battery_pct    = 100u;
static uint32_t g_last_hb_ms     = 0;

/* Alert retry state */
static bool     g_alert_pending  = false;
static uint16_t g_alert_seq      = 0;
static uint8_t  g_alert_risk     = 0;
static uint32_t g_alert_next_ms  = 0;
static uint32_t g_alert_backoff  = 500u;

/* Radio power state */
static bool     g_radio_on       = false;
static uint32_t g_radio_off_ms   = 0;

static uint16_t sg_crc16_ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t b = 0; b < 8; ++b) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

static void write_u16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void encode_frame(uint8_t type, uint16_t seq, uint8_t risk, uint8_t flags, uint8_t out[SG_FRAME_LEN]) {
    out[0] = SG_START_BYTE;
    out[1] = SG_PROTO_VERSION;
    write_u16_le(&out[2], g_cfg.device_id);
    write_u16_le(&out[4], seq);
    out[6] = type;
    out[7] = risk;
    out[8] = g_battery_pct;
    out[9] = flags;
    uint16_t crc = sg_crc16_ccitt(&out[1], 9);
    write_u16_le(&out[10], crc);
}

#if !defined(SG_LINK_NOOP)
static void on_espnow_recv(const uint8_t *mac_addr, const uint8_t *data, int len) {
    (void)mac_addr;
    if (data == NULL || len != SG_FRAME_LEN) {
        return;
    }
    if (data[0] != SG_START_BYTE || data[1] != SG_PROTO_VERSION) {
        return;
    }
    if (sg_crc16_ccitt(&data[1], 9) != read_u16_le(&data[10])) {
        return;
    }
    uint16_t dev_id = read_u16_le(&data[2]);
    if (dev_id != g_cfg.device_id) {
        return;
    }
    uint16_t seq   = read_u16_le(&data[4]);
    uint8_t  type  = data[6];
    uint8_t  risk  = data[7];
    uint8_t  flags = data[9];

    if (type == SG_TYPE_ACK_ALERT && g_alert_pending && seq == g_alert_seq) {
        g_alert_pending = false;
    }
    if (g_cfg.rx_cb != NULL) {
        g_cfg.rx_cb(type, seq, risk, flags);
    }
}

static void radio_wake(void) {
    if (g_radio_on) {
        return;
    }
    WiFi.mode(WIFI_STA);
    esp_wifi_start();
    if (esp_now_init() == ESP_OK) {
        esp_now_register_recv_cb(on_espnow_recv);
        esp_now_peer_info_t peer;
        memset(&peer, 0, sizeof(peer));
        memcpy(peer.peer_addr, g_cfg.bridge_mac, 6);
        peer.channel = 0;
        peer.encrypt = false;
        esp_now_add_peer(&peer);
    }
    g_radio_on = true;
}

static void radio_sleep(void) {
    if (!g_radio_on) {
        return;
    }
    esp_now_deinit();
    esp_wifi_stop();
    WiFi.mode(WIFI_OFF);
    g_radio_on = false;
}
#else
static void radio_wake(void)  { g_radio_on = true; }
static void radio_sleep(void) { g_radio_on = false; }
#endif

static void send_frame_now(uint8_t type, uint16_t seq, uint8_t risk, uint8_t flags, uint32_t now_ms) {
    uint8_t frame[SG_FRAME_LEN];
    encode_frame(type, seq, risk, flags, frame);
    radio_wake();
#if !defined(SG_LINK_NOOP)
    esp_now_send(g_cfg.bridge_mac, frame, SG_FRAME_LEN);
#else
    (void)frame;
#endif
    g_radio_off_ms = now_ms + SG_LINK_ACK_WINDOW_MS;
}

void sg_link_init(const struct sg_link_config *cfg) {
    if (cfg != NULL) {
        g_cfg = *cfg;
    } else {
        memset(&g_cfg, 0, sizeof(g_cfg));
    }
    if (g_cfg.heartbeat_interval_ms == 0u) {
        g_cfg.heartbeat_interval_ms = SG_LINK_HEARTBEAT_INTERVAL_MS;
    }
    g_seq           = 0;
    g_alert_pending = false;
    g_last_hb_ms    = 0;
    radio_sleep();
}

void sg_link_set_battery(uint8_t battery_pct) {
    g_battery_pct = (battery_pct > 100u) ? 100u : battery_pct;
}

void sg_link_send_alert(uint8_t risk) {
    g_alert_seq     = g_seq++;
    g_alert_risk    = risk;
    g_alert_pending = true;
    g_alert_backoff = 500u;
    g_alert_next_ms = 0; /* send on next tick */
}

void sg_link_send_fault(uint8_t flags) {
    send_frame_now(SG_TYPE_FAULT, g_seq++, 0u, flags, 0u);
}

void sg_link_send_review(void) {
    send_frame_now(SG_TYPE_REVIEW, g_seq++, 0u, SG_FLAG_BTN_REVIEW, 0u);
}

void sg_link_tick(uint32_t now_ms) {
    if (g_alert_pending && (g_alert_next_ms == 0u || (int32_t)(now_ms - g_alert_next_ms) >= 0)) {
        send_frame_now(SG_TYPE_ALERT, g_alert_seq, g_alert_risk, 0u, now_ms);
        g_alert_next_ms = now_ms + g_alert_backoff;
        if (g_alert_backoff < 8000u) {
            g_alert_backoff *= 2u;
        }
    }

    if ((now_ms - g_last_hb_ms) >= g_cfg.heartbeat_interval_ms) {
        g_last_hb_ms = now_ms;
        send_frame_now(SG_TYPE_HEARTBEAT, g_seq++, 0u, 0u, now_ms);
    }

    if (g_radio_on && !g_alert_pending && (int32_t)(now_ms - g_radio_off_ms) >= 0) {
        radio_sleep();
    }
}
