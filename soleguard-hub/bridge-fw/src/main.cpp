#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <stdint.h>
#include <string.h>

#include "wearable_registry.h"

/* Pin configuration (override via build_flags if needed) */
#ifndef PIN_BUZZER
#define PIN_BUZZER 25
#endif

#ifndef PIN_LED
#define PIN_LED 2
#endif

#ifndef PIN_BTN_ACK
#define PIN_BTN_ACK 4
#endif

/* Protocol constants (mirrors common/sg_proto.h & docs/PROTOCOL.md) */
#define SG_FRAME_LEN            12u
#define SG_START_BYTE           0xA5u
#define SG_PROTO_VERSION        0x01u

#define SG_TYPE_ACK_ALERT       0x10u
#define SG_TYPE_CMD_BUZZ        0x20u
#define SG_TYPE_CMD_LED         0x21u
#define SG_TYPE_BRIDGE_BTN_ACK  0x22u
#define SG_TYPE_BRIDGE_HELLO    0x23u

#define HUB_SILENT_TIMEOUT_MS   10000u
#define HELLO_INTERVAL_MS       5000u
#define BTN_DEBOUNCE_MS         30u

/* Ring buffer for ESP-NOW RX -> UART TX */
#define RX_QUEUE_CAP 16

struct rx_item {
    uint8_t frame[SG_FRAME_LEN];
    uint8_t mac[6];
};

static struct rx_item g_rx_queue[RX_QUEUE_CAP];
static volatile uint8_t g_rx_head = 0;
static volatile uint8_t g_rx_tail = 0;
static portMUX_TYPE g_rx_mux = portMUX_INITIALIZER_UNLOCKED;

/* UART RX resync buffer */
static uint8_t g_uart_buf[64];
static size_t  g_uart_len = 0;

/* State */
static uint32_t g_last_hub_rx_ms = 0;
static uint32_t g_last_hello_ms  = 0;
static uint16_t g_bridge_seq     = 0;

static uint8_t  g_buzz_level     = 0;
static uint8_t  g_led_cmd        = 0;

/* Button debounce state */
static int      g_btn_last_raw   = HIGH;
static int      g_btn_stable     = HIGH;
static uint32_t g_btn_change_ms  = 0;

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

static uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void write_u16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static bool frame_is_valid(const uint8_t buf[SG_FRAME_LEN]) {
    if (buf[0] != SG_START_BYTE || buf[1] != SG_PROTO_VERSION) {
        return false;
    }
    uint16_t expected = sg_crc16_ccitt(&buf[1], 9);
    uint16_t got = read_u16_le(&buf[10]);
    return expected == got;
}

static void encode_bridge_frame(uint8_t type, uint16_t device_id, uint8_t risk, uint8_t out[SG_FRAME_LEN]) {
    out[0] = SG_START_BYTE;
    out[1] = SG_PROTO_VERSION;
    write_u16_le(&out[2], device_id);
    write_u16_le(&out[4], g_bridge_seq++);
    out[6] = type;
    out[7] = risk;
    out[8] = 100u; /* battery N/A for bridge */
    out[9] = 0u;   /* flags */
    uint16_t crc = sg_crc16_ccitt(&out[1], 9);
    write_u16_le(&out[10], crc);
}

static void OnDataRecv(const uint8_t *mac_addr, const uint8_t *data, int data_len) {
    if (mac_addr == NULL || data == NULL || data_len != SG_FRAME_LEN) {
        return;
    }
    if (!frame_is_valid(data)) {
        return;
    }
    portENTER_CRITICAL_ISR(&g_rx_mux);
    uint8_t next_head = (uint8_t)((g_rx_head + 1u) % RX_QUEUE_CAP);
    if (next_head != g_rx_tail) {
        memcpy(g_rx_queue[g_rx_head].frame, data, SG_FRAME_LEN);
        memcpy(g_rx_queue[g_rx_head].mac, mac_addr, 6);
        g_rx_head = next_head;
    }
    portEXIT_CRITICAL_ISR(&g_rx_mux);
}

static void forward_ack_to_wearable(const uint8_t frame[SG_FRAME_LEN]) {
    uint16_t device_id = read_u16_le(&frame[2]);
    uint8_t mac[6];
    if (!wearable_registry_lookup(device_id, mac)) {
        return;
    }
    if (!esp_now_is_peer_exist(mac)) {
        esp_now_peer_info_t peerInfo;
        memset(&peerInfo, 0, sizeof(peerInfo));
        memcpy(peerInfo.peer_addr, mac, 6);
        peerInfo.channel = 0;
        peerInfo.encrypt = false;
        if (esp_now_add_peer(&peerInfo) != ESP_OK) {
            return;
        }
    }
    esp_now_send(mac, frame, SG_FRAME_LEN);
}

static void handle_hub_frame(const uint8_t frame[SG_FRAME_LEN], uint32_t now_ms) {
    g_last_hub_rx_ms = now_ms;
    uint8_t type = frame[6];
    uint8_t risk = frame[7];

    switch (type) {
        case SG_TYPE_CMD_BUZZ:
            g_buzz_level = risk;
            break;
        case SG_TYPE_CMD_LED:
            g_led_cmd = risk;
            break;
        case SG_TYPE_ACK_ALERT:
            forward_ack_to_wearable(frame);
            break;
        default:
            break;
    }
}

static void process_uart_rx(uint32_t now_ms) {
    while (Serial.available() > 0 && g_uart_len < sizeof(g_uart_buf)) {
        int c = Serial.read();
        if (c < 0) {
            break;
        }
        g_uart_buf[g_uart_len++] = (uint8_t)c;
    }

    size_t pos = 0;
    while (pos + SG_FRAME_LEN <= g_uart_len) {
        if (g_uart_buf[pos] != SG_START_BYTE || g_uart_buf[pos + 1] != SG_PROTO_VERSION) {
            pos++;
            continue;
        }
        if (frame_is_valid(&g_uart_buf[pos])) {
            handle_hub_frame(&g_uart_buf[pos], now_ms);
            pos += SG_FRAME_LEN;
        } else {
            pos++;
        }
    }

    if (pos > 0) {
        size_t rem = g_uart_len - pos;
        if (rem > 0) {
            memmove(g_uart_buf, &g_uart_buf[pos], rem);
        }
        g_uart_len = rem;
    }
}

static void flush_espnow_to_uart(void) {
    while (true) {
        struct rx_item item;
        bool has_item = false;

        portENTER_CRITICAL(&g_rx_mux);
        if (g_rx_tail != g_rx_head) {
            item = g_rx_queue[g_rx_tail];
            g_rx_tail = (uint8_t)((g_rx_tail + 1u) % RX_QUEUE_CAP);
            has_item = true;
        }
        portEXIT_CRITICAL(&g_rx_mux);

        if (!has_item) {
            break;
        }

        uint16_t device_id = read_u16_le(&item.frame[2]);
        wearable_registry_learn(device_id, item.mac);
        Serial.write(item.frame, SG_FRAME_LEN);
    }
}

static void update_button(uint32_t now_ms) {
    int raw = digitalRead(PIN_BTN_ACK);
    if (raw != g_btn_last_raw) {
        g_btn_last_raw = raw;
        g_btn_change_ms = now_ms;
    }
    if ((now_ms - g_btn_change_ms) >= BTN_DEBOUNCE_MS && raw != g_btn_stable) {
        g_btn_stable = raw;
        if (g_btn_stable == LOW) {
            uint8_t frame[SG_FRAME_LEN];
            encode_bridge_frame(SG_TYPE_BRIDGE_BTN_ACK, 0u, 0u, frame);
            Serial.write(frame, SG_FRAME_LEN);
        }
    }
}

static void update_outputs(uint32_t now_ms) {
    /* Status LED: solid = hub talking, slow blink = no hub traffic > 10s */
    bool hub_silent = (now_ms - g_last_hub_rx_ms) > HUB_SILENT_TIMEOUT_MS;
    if (hub_silent) {
        bool blink_on = ((now_ms / 500u) % 2u) == 0u;
        digitalWrite(PIN_LED, blink_on ? HIGH : LOW);
    } else {
        /* Hub is talking: solid ON (or off if CMD_LED explicitly 0? Keep solid for health) */
        digitalWrite(PIN_LED, (g_led_cmd == 0 && false) ? LOW : HIGH);
    }

    /* Non-blocking buzzer pattern */
    if (g_buzz_level == 0u) {
        digitalWrite(PIN_BUZZER, LOW);
    } else if (g_buzz_level == 4u) {
        /* Silent-device pattern: short chirp every 2s */
        bool on = (now_ms % 2000u) < 100u;
        digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
    } else {
        /* Escalation 1..3: faster duty cycle */
        uint32_t period = (g_buzz_level >= 3u) ? 250u : (g_buzz_level == 2u ? 500u : 1000u);
        bool on = (now_ms % period) < (period / 2u);
        digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
    }
}

void setup(void) {
    Serial.begin(115200);
    pinMode(PIN_BUZZER, OUTPUT);
    pinMode(PIN_LED, OUTPUT);
    pinMode(PIN_BTN_ACK, INPUT_PULLUP);
    digitalWrite(PIN_BUZZER, LOW);
    digitalWrite(PIN_LED, LOW);

    wearable_registry_init();

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    if (esp_now_init() == ESP_OK) {
        esp_now_register_recv_cb(OnDataRecv);
    }

    g_last_hub_rx_ms = millis();
    g_last_hello_ms  = millis();
}

void loop(void) {
    uint32_t now_ms = millis();

    flush_espnow_to_uart();
    process_uart_rx(now_ms);
    update_button(now_ms);
    update_outputs(now_ms);

    if ((now_ms - g_last_hello_ms) >= HELLO_INTERVAL_MS) {
        g_last_hello_ms = now_ms;
        uint8_t hello[SG_FRAME_LEN];
        encode_bridge_frame(SG_TYPE_BRIDGE_HELLO, 0u, 0u, hello);
        Serial.write(hello, SG_FRAME_LEN);
    }
}
