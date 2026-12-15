#include "sg_conf.h"
#include <stdlib.h>
#include <string.h>

static void copy_str(char *dst, size_t dst_sz, const char *src) {
    size_t i = 0;
    while (i + 1 < dst_sz && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void sg_conf_defaults(struct sg_config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->heartbeat_interval_s  = 60;
    cfg->silent_after_missed   = 3;
    cfg->lowbatt_pct           = 20;
    cfg->alert_ack_timeout_s   = 60;
    cfg->escalation_max_levels = 3;
    cfg->alert_cooldown_s      = 300;
    cfg->alertd_priority       = 30;
    cfg->ui_priority           = 10;
    cfg->critical_cpu_pct      = 40;
    copy_str(cfg->journal_path, sizeof(cfg->journal_path), "/data/soleguard/journal.bin");
    copy_str(cfg->status_path, sizeof(cfg->status_path), "/data/soleguard/status.txt");
    copy_str(cfg->transport, sizeof(cfg->transport), "tcp:127.0.0.1:9000");
    cfg->max_devices           = 64;
    cfg->restart_delay_ms      = 200;
    cfg->watchdog_enabled      = 0;
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    return p;
}

int sg_conf_load_line(struct sg_config *cfg, const char *line) {
    const char *p = skip_ws(line);
    if (*p == '\0' || *p == '#') {
        return 0;
    }
    const char *eq = strchr(p, '=');
    if (!eq) {
        return -1;
    }
    size_t klen = (size_t)(eq - p);
    while (klen > 0 && (p[klen - 1] == ' ' || p[klen - 1] == '\t')) {
        klen--;
    }
    char key[64];
    if (klen == 0 || klen >= sizeof(key)) {
        return -1;
    }
    memcpy(key, p, klen);
    key[klen] = '\0';

    const char *val = skip_ws(eq + 1);
    char vbuf[SG_MAX_PATH_LEN];
    size_t vlen = strlen(val);
    while (vlen > 0 && (val[vlen - 1] == '\r' || val[vlen - 1] == '\n' ||
                        val[vlen - 1] == ' '  || val[vlen - 1] == '\t')) {
        vlen--;
    }
    if (vlen >= sizeof(vbuf)) {
        vlen = sizeof(vbuf) - 1;
    }
    memcpy(vbuf, val, vlen);
    vbuf[vlen] = '\0';

    if (strcmp(key, "heartbeat_interval_s") == 0) cfg->heartbeat_interval_s = (uint32_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "silent_after_missed") == 0) cfg->silent_after_missed = (uint32_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "lowbatt_pct") == 0) cfg->lowbatt_pct = (uint8_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "alert_ack_timeout_s") == 0) cfg->alert_ack_timeout_s = (uint32_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "escalation_max_levels") == 0) cfg->escalation_max_levels = (uint8_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "alert_cooldown_s") == 0) cfg->alert_cooldown_s = (uint32_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "alertd_priority") == 0) cfg->alertd_priority = (int)strtol(vbuf, NULL, 10);
    else if (strcmp(key, "ui_priority") == 0) cfg->ui_priority = (int)strtol(vbuf, NULL, 10);
    else if (strcmp(key, "critical_cpu_pct") == 0) cfg->critical_cpu_pct = (int)strtol(vbuf, NULL, 10);
    else if (strcmp(key, "journal_path") == 0) copy_str(cfg->journal_path, sizeof(cfg->journal_path), vbuf);
    else if (strcmp(key, "status_path") == 0) copy_str(cfg->status_path, sizeof(cfg->status_path), vbuf);
    else if (strcmp(key, "transport") == 0) copy_str(cfg->transport, sizeof(cfg->transport), vbuf);
    else if (strcmp(key, "max_devices") == 0) cfg->max_devices = (uint32_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "restart_delay_ms") == 0) cfg->restart_delay_ms = (uint32_t)strtoul(vbuf, NULL, 10);
    else if (strcmp(key, "watchdog_enabled") == 0) cfg->watchdog_enabled = (int)strtol(vbuf, NULL, 10);
    else return -1;

    return 0;
}

static void env_override_u32(const char *env_name, uint32_t *target) {
    const char *v = getenv(env_name);
    if (v && *v) {
        *target = (uint32_t)strtoul(v, NULL, 10);
    }
}

void sg_conf_apply_env(struct sg_config *cfg) {
    env_override_u32("SG_HEARTBEAT_INTERVAL_S", &cfg->heartbeat_interval_s);
    env_override_u32("SG_ALERT_ACK_TIMEOUT_S", &cfg->alert_ack_timeout_s);
    env_override_u32("SG_ALERT_COOLDOWN_S", &cfg->alert_cooldown_s);
}
