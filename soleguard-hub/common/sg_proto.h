#ifndef SG_PROTO_H
#define SG_PROTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_FRAME_LEN      12u
#define SG_START_BYTE     0xA5u
#define SG_PROTO_VERSION  0x01u

/* Frame types */
#define SG_TYPE_HEARTBEAT       0x01u
#define SG_TYPE_ALERT           0x02u
#define SG_TYPE_FAULT           0x03u
#define SG_TYPE_REVIEW          0x04u
#define SG_TYPE_ACK_ALERT       0x10u
#define SG_TYPE_CMD_BUZZ        0x20u
#define SG_TYPE_CMD_LED         0x21u
#define SG_TYPE_BRIDGE_BTN_ACK  0x22u
#define SG_TYPE_BRIDGE_HELLO    0x23u

/* Risk levels */
#define SG_RISK_NORMAL    0u
#define SG_RISK_TEMP      1u
#define SG_RISK_PRESSURE  2u
#define SG_RISK_HIGH      3u

/* Flags */
#define SG_FLAG_SENSOR_FAULT  (1u << 0)
#define SG_FLAG_LOOSE_WRAP    (1u << 1)
#define SG_FLAG_LOW_BATT      (1u << 2)
#define SG_FLAG_BTN_REVIEW    (1u << 3)

struct sg_frame {
    uint16_t device_id;
    uint16_t seq;
    uint8_t  type;
    uint8_t  risk;
    uint8_t  battery;
    uint8_t  flags;
};

struct sg_event {
    struct sg_frame frame;
    uint64_t        rx_time_ms;
    uint32_t        seq_gaps;
};

struct sg_seq_tracker {
    uint16_t last_seq;
    uint8_t  initialized;
    uint32_t total_gaps;
};

uint16_t sg_crc16_ccitt(const uint8_t *data, size_t len);
void     sg_frame_encode(const struct sg_frame *f, uint8_t out[SG_FRAME_LEN]);

/*
 * Scans buf[0..len-1] for a valid 12-byte frame.
 * Returns 1 if a valid frame was decoded into *out (*consumed = bytes up to end of frame).
 * Returns 0 if more bytes are needed (*consumed = bytes of garbage skipped before potential 0xA5).
 */
int      sg_frame_decode(const uint8_t *buf, size_t len, struct sg_frame *out, size_t *consumed);

/* Updates per-device sequence tracker; returns number of missed sequences (0 if none or first). */
uint32_t sg_seq_update(struct sg_seq_tracker *trk, uint16_t seq);

#ifdef __cplusplus
}
#endif

#endif /* SG_PROTO_H */
