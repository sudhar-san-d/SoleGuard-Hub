#include "../../common/sg_proto.h"
#include "../../common/sg_core.h"
#include "../../common/sg_journal.h"
#include "../../common/sg_conf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_tests_run = 0;
static int g_tests_failed = 0;

#define ASSERT_TRUE(cond) do { \
    g_tests_run++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_tests_failed++; \
    } \
} while (0)

#define ASSERT_EQ(a, b) ASSERT_TRUE((a) == (b))

/* In-memory journal mock */
struct mem_jrn {
    uint8_t data[4096];
    size_t  len;
    size_t  pos;
    int     syncs;
};

static int mem_write(void *ctx, const void *buf, size_t len) {
    struct mem_jrn *m = (struct mem_jrn *)ctx;
    if (m->len + len > sizeof(m->data)) return -1;
    memcpy(m->data + m->len, buf, len);
    m->len += len;
    return (int)len;
}

static int mem_read(void *ctx, void *buf, size_t len) {
    struct mem_jrn *m = (struct mem_jrn *)ctx;
    if (m->pos >= m->len) return 0;
    size_t avail = m->len - m->pos;
    size_t n = avail < len ? avail : len;
    memcpy(buf, m->data + m->pos, n);
    m->pos += n;
    return (int)n;
}

static int mem_sync(void *ctx) {
    struct mem_jrn *m = (struct mem_jrn *)ctx;
    m->syncs++;
    return 0;
}

static void test_proto_and_fuzz(void) {
    struct sg_frame f = { .device_id = 42, .seq = 7, .type = SG_TYPE_ALERT,
                          .risk = SG_RISK_HIGH, .battery = 85, .flags = 0 };
    uint8_t buf[32];
    buf[0] = 0x00; buf[1] = 0xA5; buf[2] = 0x99; /* garbage + false 0xA5 */
    sg_frame_encode(&f, &buf[3]);

    struct sg_frame out;
    size_t consumed = 0;
    int ok = sg_frame_decode(buf, 3 + SG_FRAME_LEN, &out, &consumed);
    ASSERT_EQ(ok, 1);
    ASSERT_EQ(consumed, 3 + SG_FRAME_LEN);
    ASSERT_EQ(out.device_id, 42);
    ASSERT_EQ(out.seq, 7);
    ASSERT_EQ(out.type, SG_TYPE_ALERT);

    /* Fuzz 10,000 random buffers */
    srand(12345);
    uint8_t fuzz[64];
    for (int i = 0; i < 10000; i++) {
        size_t flen = (size_t)(rand() % 64);
        for (size_t j = 0; j < flen; j++) fuzz[j] = (uint8_t)(rand() & 0xFF);
        size_t c = 0;
        (void)sg_frame_decode(fuzz, flen, &out, &c);
        ASSERT_TRUE(c <= flen);
    }

    /* Seq gap tracking */
    struct sg_seq_tracker trk = {0};
    ASSERT_EQ(sg_seq_update(&trk, 10), 0);
    ASSERT_EQ(sg_seq_update(&trk, 11), 0);
    ASSERT_EQ(sg_seq_update(&trk, 14), 2);
    ASSERT_EQ(trk.total_gaps, 2);
}

static void test_core_state_machine(void) {
    struct sg_config cfg;
    sg_conf_defaults(&cfg);
    cfg.heartbeat_interval_s = 2;
    cfg.silent_after_missed = 3;
    cfg.alert_ack_timeout_s = 5;
    cfg.escalation_max_levels = 3;
    cfg.alert_cooldown_s = 10;

    struct sg_device dev;
    sg_device_init(&dev, 1, 1000);

    /* ALERT -> ALERTING */
    struct sg_event ev = { .frame = {1, 1, SG_TYPE_ALERT, SG_RISK_HIGH, 90, 0}, .rx_time_ms = 2000 };
    struct sg_actions act = sg_core_on_event(&dev, &ev, &cfg);
    ASSERT_EQ(dev.alert_state, SG_ALERT_ALERTING);
    ASSERT_TRUE((act.mask & SG_ACT_JOURNAL) && (act.mask & SG_ACT_ACK_WEARABLE) && (act.mask & SG_ACT_BUZZ));
    ASSERT_EQ(act.buzz_level, 1);

    /* Duplicate ALERT -> re-ACK only, no re-buzz */
    act = sg_core_on_event(&dev, &ev, &cfg);
    ASSERT_TRUE((act.mask & SG_ACT_ACK_WEARABLE) != 0);
    ASSERT_TRUE((act.mask & SG_ACT_BUZZ) == 0);

    /* Escalation */
    act = sg_core_tick(&dev, 7000, SG_HUB_OK, &cfg);
    ASSERT_EQ(dev.esc_level, 2);
    ASSERT_EQ(act.buzz_level, 2);
    act = sg_core_tick(&dev, 12000, SG_HUB_OK, &cfg);
    ASSERT_EQ(dev.esc_level, 3);
    act = sg_core_tick(&dev, 17000, SG_HUB_OK, &cfg);
    ASSERT_TRUE((dev.dev_flags & SG_DEV_FLAG_UNACKED) != 0);

    /* ACK -> ACKED */
    act = sg_core_on_ack(&dev, 18000);
    ASSERT_EQ(dev.alert_state, SG_ALERT_ACKED);
    ASSERT_EQ(act.buzz_level, 0);

    /* Cooldown -> IDLE */
    act = sg_core_tick(&dev, 28000, SG_HUB_OK, &cfg);
    ASSERT_EQ(dev.alert_state, SG_ALERT_IDLE);

    /* DEGRADED freezes liveness */
    act = sg_core_tick(&dev, 100000, SG_HUB_DEGRADED, &cfg);
    ASSERT_EQ(dev.link_state, SG_LINK_OK);

    /* OK hub detects SILENT */
    act = sg_core_tick(&dev, 100000, SG_HUB_OK, &cfg);
    ASSERT_EQ(dev.link_state, SG_LINK_SILENT);
    ASSERT_EQ(act.buzz_level, 4);

    /* Heartbeat recovers SILENT -> OK */
    struct sg_event hb = { .frame = {1, 2, SG_TYPE_HEARTBEAT, SG_RISK_NORMAL, 15, 0}, .rx_time_ms = 101000 };
    act = sg_core_on_event(&dev, &hb, &cfg);
    ASSERT_EQ(dev.link_state, SG_LINK_OK);
    ASSERT_TRUE((dev.dev_flags & SG_DEV_FLAG_LOWBATT) != 0);
}

static void test_journal_replay(void) {
    struct mem_jrn m = {0};
    struct sg_journal_io io = { .ctx = &m, .read = mem_read, .write = mem_write, .sync = mem_sync };

    ASSERT_EQ(sg_journal_append(&io, SG_JRN_ALERT, 5, 1, 1, 1000), 0);
    ASSERT_EQ(sg_journal_append(&io, SG_JRN_ALERT, 6, 1, 1, 2000), 0);
    ASSERT_EQ(sg_journal_append(&io, SG_JRN_ACK, 5, 0, 0, 3000), 0);
    ASSERT_EQ(m.syncs, 3);

    /* Append corrupt tail bytes */
    m.data[m.len++] = 0xDE;
    m.data[m.len++] = 0xAD;

    struct sg_device devs[8];
    memset(devs, 0, sizeof(devs));
    uint32_t replayed = 0, corrupt = 0;
    ASSERT_EQ(sg_journal_replay(&io, devs, 8, &replayed, &corrupt), 0);
    ASSERT_EQ(replayed, 3);
    ASSERT_EQ(corrupt, 1);
    ASSERT_EQ(devs[0].device_id, 5);
    ASSERT_EQ(devs[0].alert_state, SG_ALERT_ACKED);
    ASSERT_EQ(devs[1].device_id, 6);
    ASSERT_EQ(devs[1].alert_state, SG_ALERT_ALERTING);
}

static void test_conf(void) {
    struct sg_config cfg;
    sg_conf_defaults(&cfg);
    ASSERT_EQ(sg_conf_load_line(&cfg, "heartbeat_interval_s=15"), 0);
    ASSERT_EQ(cfg.heartbeat_interval_s, 15);
    ASSERT_EQ(sg_conf_load_line(&cfg, "# comment"), 0);
}

int main(void) {
    test_proto_and_fuzz();
    test_core_state_machine();
    test_journal_replay();
    test_conf();
    printf("unit tests: %d run, %d failed\n", g_tests_run, g_tests_failed);
    return g_tests_failed ? 1 : 0;
}
