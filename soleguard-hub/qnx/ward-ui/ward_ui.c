#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <inttypes.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sg_conf.h"

#define WARD_UI_DEFAULT_CONF "config/soleguard.conf"
#define WARD_UI_DEFAULT_LOG  "/data/soleguard/ward_ui.log"
#define WARD_UI_POLL_MS      500
#define MAX_LINE_LEN         512

static volatile sig_atomic_t g_running = 1;

static void handle_signal(int sig) {
    (void)sig;
    g_running = 0;
}

struct ui_device {
    uint16_t id;
    char     link[16];
    char     alert[16];
    uint8_t  esc;
    uint8_t  unacked;
    uint8_t  risk;
    uint8_t  batt;
    uint8_t  flags;
    uint64_t last_rx_ms;
};

struct ui_snapshot {
    char             hub_state[16];
    uint64_t         hub_time_ms;
    uint32_t         device_count;
    struct ui_device devices[SG_MAX_DEVICES_CAP];
    uint32_t         parsed_devices;
};

static void sleep_ms(uint32_t ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000U);
    ts.tv_nsec = (long)((ms % 1000U) * 1000000UL);
    nanosleep(&ts, NULL);
}

static const char *risk_label(uint8_t risk) {
    switch (risk) {
    case 0: return "NORMAL";
    case 1: return "TEMP_WARN";
    case 2: return "PRESS_WARN";
    case 3: return "HIGH_RISK";
    default: return "UNKNOWN";
    }
}

static void load_config(struct sg_config *cfg, const char *conf_path) {
    sg_conf_defaults(cfg);
    FILE *fp = fopen(conf_path, "r");
    if (fp) {
        char line[MAX_LINE_LEN];
        while (fgets(line, sizeof(line), fp) != NULL) {
            sg_conf_load_line(cfg, line);
        }
        fclose(fp);
    }
    sg_conf_apply_env(cfg);
}

static int parse_device_line(const char *line, struct ui_device *dev) {
    unsigned int id = 0, esc = 0, unacked = 0, risk = 0, batt = 0, flags = 0;
    uint64_t last_rx_ms = 0;
    char link[16] = {0};
    char alert[16] = {0};

    int n = sscanf(
        line,
        "device=%u,link=%15[^,],alert=%15[^,],esc=%u,unacked=%u,risk=%u,batt=%u,flags=%x,last_rx_ms=%" SCNu64,
        &id, link, alert, &esc, &unacked, &risk, &batt, &flags, &last_rx_ms
    );
    if (n != 9) {
        return -1;
    }

    dev->id = (uint16_t)id;
    snprintf(dev->link, sizeof(dev->link), "%s", link);
    snprintf(dev->alert, sizeof(dev->alert), "%s", alert);
    dev->esc = (uint8_t)esc;
    dev->unacked = (uint8_t)unacked;
    dev->risk = (uint8_t)risk;
    dev->batt = (uint8_t)batt;
    dev->flags = (uint8_t)flags;
    dev->last_rx_ms = last_rx_ms;
    return 0;
}

static int read_snapshot(const char *status_path, struct ui_snapshot *snap) {
    memset(snap, 0, sizeof(*snap));
    snprintf(snap->hub_state, sizeof(snap->hub_state), "UNKNOWN");

    FILE *fp = fopen(status_path, "r");
    if (!fp) {
        return -1;
    }

    char line[MAX_LINE_LEN];
    while (fgets(line, sizeof(line), fp) != NULL) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (strncmp(line, "hub_state=", 10) == 0) {
            snprintf(snap->hub_state, sizeof(snap->hub_state), "%s", line + 10);
        } else if (strncmp(line, "hub_time_ms=", 12) == 0) {
            snap->hub_time_ms = strtoull(line + 12, NULL, 10);
        } else if (strncmp(line, "device_count=", 13) == 0) {
            snap->device_count = (uint32_t)strtoul(line + 13, NULL, 10);
        } else if (strncmp(line, "device=", 7) == 0) {
            if (snap->parsed_devices < SG_MAX_DEVICES_CAP) {
                if (parse_device_line(line, &snap->devices[snap->parsed_devices]) == 0) {
                    snap->parsed_devices++;
                }
            }
        }
    }

    fclose(fp);
    return 0;
}

static void render_table(const struct ui_snapshot *snap, const char *status_path, int snap_ok) {
    /* Clear screen and move cursor home */
    printf("\033[2J\033[H");
    printf("================================================================================\n");
    printf("  SoleGuard Hub (prototype, not certified)  |  Ward Monitor UI\n");
    printf("================================================================================\n");

    if (!snap_ok) {
        printf("  Status file : %s (waiting for alertd...)\n", status_path);
        printf("  Hub State   : UNAVAILABLE\n");
        printf("--------------------------------------------------------------------------------\n");
        fflush(stdout);
        return;
    }

    printf("  Hub State   : %-10s   Hub Time: %" PRIu64 " ms   Devices: %u\n",
           snap->hub_state, snap->hub_time_ms, snap->parsed_devices);
    printf("--------------------------------------------------------------------------------\n");
    printf("  %-6s  %-11s  %-10s  %-6s  %-8s  %-10s  %-10s\n",
           "DEV_ID", "RISK", "STATE", "LINK", "BATT(%)", "AGE(s)", "HUB_STATE");
    printf("  ------  -----------  ----------  ------  --------  ----------  ----------\n");

    if (snap->parsed_devices == 0) {
        printf("  (no active devices)\n");
    } else {
        for (uint32_t i = 0; i < snap->parsed_devices; i++) {
            const struct ui_device *d = &snap->devices[i];
            double age_s = 0.0;
            if (snap->hub_time_ms >= d->last_rx_ms) {
                age_s = (double)(snap->hub_time_ms - d->last_rx_ms) / 1000.0;
            }
            char state_buf[24];
            if (strcmp(d->alert, "ALERTING") == 0) {
                snprintf(state_buf, sizeof(state_buf), "ALERT(E%u)", d->esc);
            } else {
                snprintf(state_buf, sizeof(state_buf), "%s", d->alert);
            }
            printf("  %-6u  %-11s  %-10s  %-6s  %3u%%      %8.1f    %-10s\n",
                   d->id,
                   risk_label(d->risk),
                   state_buf,
                   d->link,
                   d->batt,
                   age_s,
                   snap->hub_state);
        }
    }
    printf("================================================================================\n");
    printf("  Press Ctrl+C to exit. Read-only view (never blocks alertd).\n");
    fflush(stdout);
}

static int snapshot_changed(const struct ui_snapshot *a, const struct ui_snapshot *b) {
    if (strcmp(a->hub_state, b->hub_state) != 0) return 1;
    if (a->parsed_devices != b->parsed_devices) return 1;
    for (uint32_t i = 0; i < a->parsed_devices; i++) {
        const struct ui_device *da = &a->devices[i];
        const struct ui_device *db = &b->devices[i];
        if (da->id != db->id ||
            strcmp(da->link, db->link) != 0 ||
            strcmp(da->alert, db->alert) != 0 ||
            da->esc != db->esc ||
            da->unacked != db->unacked ||
            da->risk != db->risk) {
            return 1;
        }
    }
    return 0;
}

static void append_log(const char *log_path, const struct ui_snapshot *snap) {
    if (!log_path || log_path[0] == '\0') {
        return;
    }
    FILE *fp = fopen(log_path, "a");
    if (!fp) {
        return;
    }
    fprintf(fp, "[hub_time_ms=%" PRIu64 "] hub_state=%s devices=%u\n",
            snap->hub_time_ms, snap->hub_state, snap->parsed_devices);
    for (uint32_t i = 0; i < snap->parsed_devices; i++) {
        const struct ui_device *d = &snap->devices[i];
        double age_s = (snap->hub_time_ms >= d->last_rx_ms)
                           ? (double)(snap->hub_time_ms - d->last_rx_ms) / 1000.0
                           : 0.0;
        fprintf(fp, "  dev=%u risk=%s state=%s esc=%u link=%s batt=%u%% age=%.1fs\n",
                d->id, risk_label(d->risk), d->alert, d->esc, d->link, d->batt, age_s);
    }
    fclose(fp);
}

static void print_usage(const char *prog) {
    printf("SoleGuard Hub (prototype, not certified) - ward-ui\n");
    printf("Usage: %s [-c conf_path] [-l log_path] [-i interval_ms] [-1]\n", prog);
    printf("  -c <path>   Path to soleguard.conf (default: %s)\n", WARD_UI_DEFAULT_CONF);
    printf("  -l <path>   Path to human-readable log (default: %s)\n", WARD_UI_DEFAULT_LOG);
    printf("  -i <ms>     Refresh interval in ms (default: %u)\n", WARD_UI_POLL_MS);
    printf("  -1          Render once and exit\n");
}

int main(int argc, char **argv) {
    const char *conf_path = WARD_UI_DEFAULT_CONF;
    const char *log_path = WARD_UI_DEFAULT_LOG;
    uint32_t interval_ms = WARD_UI_POLL_MS;
    int once = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            conf_path = argv[++i];
        } else if (strcmp(argv[i], "-l") == 0 && i + 1 < argc) {
            log_path = argv[++i];
        } else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            interval_ms = (uint32_t)strtoul(argv[++i], NULL, 10);
            if (interval_ms < 50) interval_ms = 50;
        } else if (strcmp(argv[i], "-1") == 0) {
            once = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        }
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    struct sg_config cfg;
    load_config(&cfg, conf_path);

    struct ui_snapshot prev_snap;
    int have_prev = 0;

    while (g_running) {
        struct ui_snapshot snap;
        int ok = (read_snapshot(cfg.status_path, &snap) == 0);
        render_table(&snap, cfg.status_path, ok);

        if (ok && (!have_prev || snapshot_changed(&prev_snap, &snap))) {
            append_log(log_path, &snap);
            prev_snap = snap;
            have_prev = 1;
        }

        if (once) {
            break;
        }
        sleep_ms(interval_ms);
    }

    return 0;
}
