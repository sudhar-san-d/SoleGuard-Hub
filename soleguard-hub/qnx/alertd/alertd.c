/*
 * alertd.c - SoleGuard Alert Daemon
 *
 * Reads struct sg_event from /dev/soleguard (QNX) or UNIX socket (host),
 * drives sg_core state machine for up to 64 devices (no dynamic alloc
 * after init), persists events to journal with fsync BEFORE acting,
 * sends ACK_ALERT and CMD_BUZZ frames, and writes atomic status snapshots.
 */

#define _POSIX_C_SOURCE 200809L

#include "sg_conf.h"
#include "sg_core.h"
#include "sg_journal.h"
#include "sg_proto.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifdef __QNXNTO__
#define SG_DEV_DEFAULT "/dev/soleguard"
#else
#define SG_DEV_DEFAULT "/tmp/soleguard.sock"
#endif

static volatile sig_atomic_t g_running = 1;

static void handle_sig(int sig)
{
    (void)sig;
    g_running = 0;
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

/* --- Journal I/O callbacks --- */
struct jrn_ctx {
    int fd;
};

static int jrn_read_cb(void *ctx, void *buf, size_t len)
{
    struct jrn_ctx *jc = (struct jrn_ctx *)ctx;
    ssize_t n = read(jc->fd, buf, len);
    if (n <= 0) return -1;
    return (n == (ssize_t)len) ? 0 : -1;
}

static int jrn_write_cb(void *ctx, const void *buf, size_t len)
{
    struct jrn_ctx *jc = (struct jrn_ctx *)ctx;
    ssize_t n = write(jc->fd, buf, len);
    return (n == (ssize_t)len) ? 0 : -1;
}

static int jrn_sync_cb(void *ctx)
{
    struct jrn_ctx *jc = (struct jrn_ctx *)ctx;
    return fsync(jc->fd);
}

/* --- Device table (static, no dynamic alloc after init) --- */
static struct sg_device g_devices[SG_MAX_DEVICES_CAP];

static struct sg_device *find_or_alloc_device(uint16_t device_id, uint64_t t_ms, uint32_t max_devs)
{
    if (max_devs > SG_MAX_DEVICES_CAP) max_devs = SG_MAX_DEVICES_CAP;
    struct sg_device *free_slot = NULL;
    for (uint32_t i = 0; i < max_devs; i++) {
        if (g_devices[i].active && g_devices[i].device_id == device_id) {
            return &g_devices[i];
        }
        if (!g_devices[i].active && !free_slot) {
            free_slot = &g_devices[i];
        }
    }
    if (free_slot) {
        sg_device_init(free_slot, device_id, t_ms);
    }
    return free_slot;
}

/* --- Transport open (QNX /dev/soleguard or host UNIX socket) --- */
static int open_radio_dev(const char *path)
{
#ifdef __QNXNTO__
    return open(path, O_RDWR);
#else
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
#endif
}

static void send_cmd_frame(int radio_fd, uint8_t type, uint16_t device_id, uint16_t seq, uint8_t risk)
{
    if (radio_fd < 0) return;
    struct sg_frame f;
    memset(&f, 0, sizeof(f));
    f.device_id = device_id;
    f.seq = seq;
    f.type = type;
    f.risk = risk;
    uint8_t raw[SG_FRAME_LEN];
    sg_frame_encode(&f, raw);
    (void)write(radio_fd, raw, SG_FRAME_LEN);
}

static void write_status_snapshot(const struct sg_config *cfg, enum sg_hub_state hub_state, uint64_t t_ms)
{
    char tmp_path[SG_MAX_PATH_LEN + 8];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", cfg->status_path);

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) return;

    fprintf(fp, "{\n");
    fprintf(fp, "  \"hub_state\": \"%s\",\n", hub_state == SG_HUB_OK ? "OK" : "DEGRADED");
    fprintf(fp, "  \"timestamp_ms\": %llu,\n", (unsigned long long)t_ms);
    fprintf(fp, "  \"devices\": [\n");

    int first = 1;
    uint32_t limit = cfg->max_devices <= SG_MAX_DEVICES_CAP ? cfg->max_devices : SG_MAX_DEVICES_CAP;
    for (uint32_t i = 0; i < limit; i++) {
        const struct sg_device *d = &g_devices[i];
        if (!d->active) continue;
        fprintf(fp,
                "%s    {\"id\": %u, \"link\": \"%s\", \"alert\": \"%s\", \"esc\": %u, \"risk\": %u, \"batt\": %u, \"flags\": %u}",
                first ? "" : ",\n",
                d->device_id,
                d->link_state == SG_LINK_OK ? "OK" : "SILENT",
                d->alert_state == SG_ALERT_IDLE ? "IDLE" :
                    (d->alert_state == SG_ALERT_ALERTING ? "ALERTING" : "ACKED"),
                d->esc_level,
                d->last_risk,
                d->battery,
                d->dev_flags);
        first = 0;
    }
    fprintf(fp, "\n  ]\n}\n");
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);

    rename(tmp_path, cfg->status_path);
}

static void execute_actions(const struct sg_actions *act,
                            const struct sg_device *dev,
                            const struct sg_journal_io *jio,
                            int radio_fd,
                            uint64_t t_ms,
                            int *need_status)
{
    if (act->mask & SG_ACT_JOURNAL) {
        /* Write journal FIRST with fsync */
        sg_journal_append(jio, act->journal_type, dev->device_id,
                          act->ack_seq, act->buzz_level, t_ms);
    }
    if (act->mask & SG_ACT_ACK_WEARABLE) {
        send_cmd_frame(radio_fd, SG_TYPE_ACK_ALERT, act->ack_device_id, act->ack_seq, 0);
    }
    if (act->mask & SG_ACT_BUZZ) {
        send_cmd_frame(radio_fd, SG_TYPE_CMD_BUZZ, 0, 0, act->buzz_level);
    }
    if (act->mask & SG_ACT_STATUS) {
        *need_status = 1;
    }
}

int main(int argc, char **argv)
{
    struct sg_config cfg;
    sg_conf_defaults(&cfg);
    sg_conf_apply_env(&cfg);

    const char *dev_path = getenv("SG_DEV_PATH");
    if (!dev_path || !dev_path[0]) dev_path = SG_DEV_DEFAULT;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-d") == 0 && i + 1 < argc) {
            dev_path = argv[++i];
        } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            FILE *cf = fopen(argv[++i], "r");
            if (cf) {
                char line[512];
                while (fgets(line, sizeof(line), cf)) {
                    sg_conf_load_line(&cfg, line);
                }
                fclose(cf);
            }
        }
    }

    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);

    int jfd = open(cfg.journal_path, O_RDWR | O_CREAT | O_APPEND, 0644);
    if (jfd < 0) {
        perror("open journal");
        return 1;
    }
    struct jrn_ctx jc = { .fd = jfd };
    struct sg_journal_io jio = {
        .ctx = &jc,
        .read = jrn_read_cb,
        .write = jrn_write_cb,
        .sync = jrn_sync_cb
    };

    /* Replay existing journal on startup */
    lseek(jfd, 0, SEEK_SET);
    uint32_t replayed = 0, corrupt = 0;
    sg_journal_replay(&jio, g_devices, SG_MAX_DEVICES_CAP, &replayed, &corrupt);
    lseek(jfd, 0, SEEK_END);
    fprintf(stderr, "alertd: replayed %u journal records (%u corrupt)\n", replayed, corrupt);

    int radio_fd = -1;
    int backoff_ms = 500;
    enum sg_hub_state hub_state = SG_HUB_DEGRADED;
    uint64_t last_tick_ms = now_ms();

    write_status_snapshot(&cfg, hub_state, last_tick_ms);

    while (g_running) {
        if (radio_fd < 0) {
            radio_fd = open_radio_dev(dev_path);
            if (radio_fd < 0) {
                hub_state = SG_HUB_DEGRADED;
                write_status_snapshot(&cfg, hub_state, now_ms());
                struct timespec ts = { .tv_sec = backoff_ms / 1000,
                                       .tv_nsec = (backoff_ms % 1000) * 1000000L };
                nanosleep(&ts, NULL);
                if (backoff_ms < 5000) backoff_ms *= 2;
                continue;
            }
            backoff_ms = 500;
            hub_state = SG_HUB_OK;
            write_status_snapshot(&cfg, hub_state, now_ms());
            fprintf(stderr, "alertd: connected to %s\n", dev_path);
        }

        struct pollfd pfd = { .fd = radio_fd, .events = POLLIN, .revents = 0 };
        int prc = poll(&pfd, 1, 1000);
        uint64_t t_ms = now_ms();
        int need_status = 0;

        if (prc > 0 && (pfd.revents & POLLIN)) {
            struct sg_event ev;
            ssize_t n = read(radio_fd, &ev, sizeof(ev));
            if (n != (ssize_t)sizeof(ev)) {
                close(radio_fd);
                radio_fd = -1;
                hub_state = SG_HUB_DEGRADED;
                write_status_snapshot(&cfg, hub_state, t_ms);
                continue;
            }

            if (ev.frame.type == SG_TYPE_BRIDGE_BTN_ACK) {
                uint32_t limit = cfg.max_devices <= SG_MAX_DEVICES_CAP ? cfg.max_devices : SG_MAX_DEVICES_CAP;
                for (uint32_t i = 0; i < limit; i++) {
                    if (g_devices[i].active && g_devices[i].alert_state == SG_ALERT_ALERTING) {
                        struct sg_actions act = sg_core_on_ack(&g_devices[i], t_ms);
                        execute_actions(&act, &g_devices[i], &jio, radio_fd, t_ms, &need_status);
                    }
                }
            } else {
                struct sg_device *dev = find_or_alloc_device(ev.frame.device_id, t_ms, cfg.max_devices);
                if (dev) {
                    struct sg_actions act = sg_core_on_event(dev, &ev, &cfg);
                    execute_actions(&act, dev, &jio, radio_fd, t_ms, &need_status);
                }
            }
        } else if (prc > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            close(radio_fd);
            radio_fd = -1;
            hub_state = SG_HUB_DEGRADED;
            write_status_snapshot(&cfg, hub_state, t_ms);
            continue;
        }

        if (t_ms - last_tick_ms >= 1000) {
            last_tick_ms = t_ms;
            uint32_t limit = cfg.max_devices <= SG_MAX_DEVICES_CAP ? cfg.max_devices : SG_MAX_DEVICES_CAP;
            for (uint32_t i = 0; i < limit; i++) {
                if (!g_devices[i].active) continue;
                struct sg_actions act = sg_core_tick(&g_devices[i], t_ms, hub_state, &cfg);
                execute_actions(&act, &g_devices[i], &jio, radio_fd, t_ms, &need_status);
            }
        }

        if (need_status) {
            write_status_snapshot(&cfg, hub_state, t_ms);
        }
    }

    if (radio_fd >= 0) close(radio_fd);
    close(jfd);
    return 0;
}
