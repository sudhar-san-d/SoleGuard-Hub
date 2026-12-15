#include "sg_journal.h"
#include "sg_proto.h"
#include <string.h>

static uint16_t rec_crc(const struct sg_journal_rec *r) {
    return sg_crc16_ccitt((const uint8_t *)r, sizeof(*r) - sizeof(r->crc16));
}

int sg_journal_append(
    const struct sg_journal_io *io,
    uint8_t type,
    uint16_t device_id,
    uint16_t seq,
    uint8_t esc_level,
    uint64_t timestamp_ms) {

    if (!io || !io->write) {
        return -1;
    }

    struct sg_journal_rec rec;
    memset(&rec, 0, sizeof(rec));
    rec.magic        = SG_JRN_MAGIC;
    rec.type         = type;
    rec.esc_level    = esc_level;
    rec.device_id    = device_id;
    rec.seq          = seq;
    rec.timestamp_ms = timestamp_ms;
    rec.crc16        = rec_crc(&rec);

    if (io->write(io->ctx, &rec, sizeof(rec)) != (int)sizeof(rec)) {
        return -1;
    }

    if (io->sync && (type == SG_JRN_ALERT || type == SG_JRN_ACK || type == SG_JRN_ESCALATE)) {
        if (io->sync(io->ctx) != 0) {
            return -1;
        }
    }
    return 0;
}

static struct sg_device *find_or_alloc_dev(struct sg_device *devices, size_t max_devices,
                                           uint16_t device_id, uint64_t ts_ms) {
    struct sg_device *free_slot = NULL;
    for (size_t i = 0; i < max_devices; i++) {
        if (devices[i].active && devices[i].device_id == device_id) {
            return &devices[i];
        }
        if (!devices[i].active && !free_slot) {
            free_slot = &devices[i];
        }
    }
    if (free_slot) {
        sg_device_init(free_slot, device_id, ts_ms);
    }
    return free_slot;
}

int sg_journal_replay(
    const struct sg_journal_io *io,
    struct sg_device *devices,
    size_t max_devices,
    uint32_t *replayed_count,
    uint32_t *corrupt_count) {

    if (replayed_count) *replayed_count = 0;
    if (corrupt_count)  *corrupt_count  = 0;
    if (!io || !io->read) {
        return -1;
    }

    struct sg_journal_rec rec;
    for (;;) {
        int n = io->read(io->ctx, &rec, sizeof(rec));
        if (n == 0) {
            break; /* EOF */
        }
        if (n < 0) {
            return -1;
        }
        if (n != (int)sizeof(rec) || rec.magic != SG_JRN_MAGIC || rec.crc16 != rec_crc(&rec)) {
            if (corrupt_count) (*corrupt_count)++;
            break; /* Stop on corrupt tail */
        }

        struct sg_device *dev = find_or_alloc_dev(devices, max_devices, rec.device_id, rec.timestamp_ms);
        if (dev) {
            switch (rec.type) {
                case SG_JRN_ALERT:
                    dev->alert_state = SG_ALERT_ALERTING;
                    dev->esc_level = rec.esc_level ? rec.esc_level : 1;
                    dev->alert_start_ms = rec.timestamp_ms;
                    dev->last_esc_ms = rec.timestamp_ms;
                    dev->last_alert_seq = rec.seq;
                    dev->has_last_alert_seq = 1;
                    break;
                case SG_JRN_ESCALATE:
                    dev->alert_state = SG_ALERT_ALERTING;
                    dev->esc_level = rec.esc_level;
                    dev->last_esc_ms = rec.timestamp_ms;
                    break;
                case SG_JRN_ACK:
                    dev->alert_state = SG_ALERT_ACKED;
                    dev->acked_ms = rec.timestamp_ms;
                    dev->esc_level = 0;
                    dev->dev_flags &= (uint8_t)~SG_DEV_FLAG_UNACKED;
                    break;
                case SG_JRN_SILENT:
                    dev->link_state = SG_LINK_SILENT;
                    break;
                case SG_JRN_RECOVER:
                    dev->link_state = SG_LINK_OK;
                    break;
                case SG_JRN_LOWBATT:
                    dev->dev_flags |= SG_DEV_FLAG_LOWBATT;
                    break;
                case SG_JRN_FAULT:
                    dev->dev_flags |= SG_DEV_FLAG_FAULT;
                    break;
                default:
                    break;
            }
        }
        if (replayed_count) (*replayed_count)++;
    }
    return 0;
}
