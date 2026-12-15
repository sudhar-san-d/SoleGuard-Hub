#ifndef SG_JOURNAL_H
#define SG_JOURNAL_H

#include "sg_core.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_JRN_MAGIC 0x53474A31u /* "SGJ1" */

/* Journal record types */
#define SG_JRN_ALERT     1u
#define SG_JRN_ACK       2u
#define SG_JRN_ESCALATE  3u
#define SG_JRN_SILENT    4u
#define SG_JRN_RECOVER   5u
#define SG_JRN_LOWBATT   6u
#define SG_JRN_FAULT     7u

struct sg_journal_rec {
    uint32_t magic;
    uint8_t  type;
    uint8_t  esc_level;
    uint16_t device_id;
    uint16_t seq;
    uint16_t reserved;
    uint64_t timestamp_ms;
    uint8_t  pad[10];
    uint16_t crc16;
};

typedef int (*sg_jrn_read_fn)(void *ctx, void *buf, size_t len);
typedef int (*sg_jrn_write_fn)(void *ctx, const void *buf, size_t len);
typedef int (*sg_jrn_sync_fn)(void *ctx);

struct sg_journal_io {
    void           *ctx;
    sg_jrn_read_fn  read;
    sg_jrn_write_fn write;
    sg_jrn_sync_fn  sync;
};

int sg_journal_append(
    const struct sg_journal_io *io,
    uint8_t type,
    uint16_t device_id,
    uint16_t seq,
    uint8_t esc_level,
    uint64_t timestamp_ms);

int sg_journal_replay(
    const struct sg_journal_io *io,
    struct sg_device *devices,
    size_t max_devices,
    uint32_t *replayed_count,
    uint32_t *corrupt_count);

#ifdef __cplusplus
}
#endif

#endif /* SG_JOURNAL_H */
