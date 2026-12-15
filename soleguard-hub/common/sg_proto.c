#include "sg_proto.h"

uint16_t sg_crc16_ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

void sg_frame_encode(const struct sg_frame *f, uint8_t out[SG_FRAME_LEN]) {
    out[0] = SG_START_BYTE;
    out[1] = SG_PROTO_VERSION;
    out[2] = (uint8_t)(f->device_id & 0xFFu);
    out[3] = (uint8_t)((f->device_id >> 8) & 0xFFu);
    out[4] = (uint8_t)(f->seq & 0xFFu);
    out[5] = (uint8_t)((f->seq >> 8) & 0xFFu);
    out[6] = f->type;
    out[7] = f->risk;
    out[8] = f->battery;
    out[9] = f->flags;
    uint16_t crc = sg_crc16_ccitt(&out[1], 9u);
    out[10] = (uint8_t)(crc & 0xFFu);
    out[11] = (uint8_t)((crc >> 8) & 0xFFu);
}

int sg_frame_decode(const uint8_t *buf, size_t len, struct sg_frame *out, size_t *consumed) {
    size_t i = 0;
    while (i < len) {
        if (buf[i] != SG_START_BYTE) {
            i++;
            continue;
        }
        if (len - i < SG_FRAME_LEN) {
            *consumed = i;
            return 0;
        }
        if (buf[i + 1] == SG_PROTO_VERSION) {
            uint16_t expected_crc = sg_crc16_ccitt(&buf[i + 1], 9u);
            uint16_t actual_crc = (uint16_t)buf[i + 10] | ((uint16_t)buf[i + 11] << 8);
            if (expected_crc == actual_crc) {
                out->device_id = (uint16_t)buf[i + 2] | ((uint16_t)buf[i + 3] << 8);
                out->seq       = (uint16_t)buf[i + 4] | ((uint16_t)buf[i + 5] << 8);
                out->type      = buf[i + 6];
                out->risk      = buf[i + 7];
                out->battery   = buf[i + 8];
                out->flags     = buf[i + 9];
                *consumed = i + SG_FRAME_LEN;
                return 1;
            }
        }
        i++;
    }
    *consumed = i;
    return 0;
}

uint32_t sg_seq_update(struct sg_seq_tracker *trk, uint16_t seq) {
    if (!trk->initialized) {
        trk->last_seq = seq;
        trk->initialized = 1;
        return 0;
    }
    uint16_t diff = (uint16_t)(seq - trk->last_seq);
    trk->last_seq = seq;
    if (diff > 1u && diff < 0x8000u) {
        uint32_t gaps = (uint32_t)(diff - 1u);
        trk->total_gaps += gaps;
        return gaps;
    }
    return 0;
}
