#ifndef SG_CONF_H
#define SG_CONF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_MAX_PATH_LEN 256
#define SG_MAX_DEVICES_CAP 64

struct sg_config {
    uint32_t heartbeat_interval_s;
    uint32_t silent_after_missed;
    uint8_t  lowbatt_pct;
    uint32_t alert_ack_timeout_s;
    uint8_t  escalation_max_levels;
    uint32_t alert_cooldown_s;
    int      alertd_priority;
    int      ui_priority;
    int      critical_cpu_pct;
    char     journal_path[SG_MAX_PATH_LEN];
    char     status_path[SG_MAX_PATH_LEN];
    char     transport[SG_MAX_PATH_LEN];
    uint32_t max_devices;
    uint32_t restart_delay_ms;
    int      watchdog_enabled;
};

void sg_conf_defaults(struct sg_config *cfg);
int  sg_conf_load_line(struct sg_config *cfg, const char *line);
void sg_conf_apply_env(struct sg_config *cfg);

#ifdef __cplusplus
}
#endif

#endif /* SG_CONF_H */
