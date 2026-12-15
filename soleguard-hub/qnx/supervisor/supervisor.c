/*
 * supervisor.c - SoleGuard Process Supervisor
 *
 * Spawns sgradio, alertd, and ward-ui; restarts any child that exits
 * after restart_delay_ms; tracks restart counts; optional hardware
 * watchdog kick; sets SCHED_FIFO/SCHED_RR priorities and APS partitions
 * under #ifdef __QNXNTO__.
 */

#define _POSIX_C_SOURCE 200809L

#include "sg_conf.h"

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef __QNXNTO__
#include <sys/neutrino.h>
#include <sys/sched_aps.h>
#endif

struct child_proc {
    const char *name;
    const char *bin_path;
    int         is_critical;
    int         sched_policy;
    int         sched_prio;
    pid_t       pid;
    uint32_t    restarts;
    int         pending_restart;
    uint64_t    restart_at_ms;
};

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

static void apply_qnx_scheduling(const struct child_proc *cp)
{
#ifdef __QNXNTO__
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = cp->sched_prio;
    if (sched_setscheduler(0, cp->sched_policy, &sp) != 0) {
        perror("sched_setscheduler");
    }

    if (cp->is_critical) {
        sched_aps_join_parms aps;
        APS_INIT_DATA(&aps);
        aps.id = 1; /* Critical partition created by buildfile/init */
        aps.pid = getpid();
        aps.tid = 0;
        (void)SchedCtl(SCHED_APS_JOIN_PARTITION, &aps, sizeof(aps));
    }
#else
    (void)cp;
#endif
}

static int spawn_child(struct child_proc *cp)
{
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        return -1;
    }
    if (pid == 0) {
        apply_qnx_scheduling(cp);
        execl(cp->bin_path, cp->name, (char *)NULL);
        perror("execl");
        _exit(127);
    }
    cp->pid = pid;
    cp->pending_restart = 0;
    fprintf(stderr, "supervisor: started %s (pid=%d, restarts=%u)\n",
            cp->name, (int)pid, cp->restarts);
    return 0;
}

static void kick_watchdog(int wdt_fd)
{
    if (wdt_fd >= 0) {
        const char ping = '1';
        (void)write(wdt_fd, &ping, 1);
    }
}

int main(int argc, char **argv)
{
    struct sg_config cfg;
    sg_conf_defaults(&cfg);
    sg_conf_apply_env(&cfg);

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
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

    const char *sgradio_bin = getenv("SG_SGRADIO_BIN");
    const char *alertd_bin  = getenv("SG_ALERTD_BIN");
    const char *ui_bin      = getenv("SG_UI_BIN");
    if (!sgradio_bin || !sgradio_bin[0]) sgradio_bin = "./sgradio";
    if (!alertd_bin  || !alertd_bin[0])  alertd_bin  = "./alertd";
    if (!ui_bin      || !ui_bin[0])      ui_bin      = "./ward-ui";

    struct child_proc children[3] = {
        { "sgradio", sgradio_bin, 1, SCHED_FIFO, cfg.alertd_priority, -1, 0, 0, 0 },
        { "alertd",  alertd_bin,  1, SCHED_FIFO, cfg.alertd_priority, -1, 0, 0, 0 },
        { "ward-ui", ui_bin,      0, SCHED_RR,   cfg.ui_priority,     -1, 0, 0, 0 }
    };

    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);

    int wdt_fd = -1;
    if (cfg.watchdog_enabled) {
        wdt_fd = open("/dev/watchdog", O_WRONLY);
        if (wdt_fd < 0) {
            fprintf(stderr, "supervisor: watchdog enabled but /dev/watchdog unavailable\n");
        }
    }

    /* Start critical processes first, then UI */
    for (int i = 0; i < 3; i++) {
        spawn_child(&children[i]);
    }

    while (g_running) {
        int status = 0;
        pid_t dead = waitpid(-1, &status, WNOHANG);
        uint64_t t_ms = now_ms();

        if (dead > 0) {
            for (int i = 0; i < 3; i++) {
                if (children[i].pid == dead) {
                    children[i].pid = -1;
                    children[i].restarts++;
                    children[i].pending_restart = 1;
                    children[i].restart_at_ms = t_ms + cfg.restart_delay_ms;
                    fprintf(stderr,
                            "supervisor: %s (pid=%d) exited (status=%d), restarting in %u ms (count=%u)\n",
                            children[i].name, (int)dead, status,
                            cfg.restart_delay_ms, children[i].restarts);
                    break;
                }
            }
        }

        for (int i = 0; i < 3; i++) {
            if (children[i].pending_restart && t_ms >= children[i].restart_at_ms) {
                spawn_child(&children[i]);
            }
        }

        kick_watchdog(wdt_fd);

        struct timespec ts = { .tv_sec = 0, .tv_nsec = 200000000L }; /* 200ms */
        nanosleep(&ts, NULL);
    }

    fprintf(stderr, "supervisor: shutting down children...\n");
    for (int i = 0; i < 3; i++) {
        if (children[i].pid > 0) {
            kill(children[i].pid, SIGTERM);
        }
    }
    for (int i = 0; i < 3; i++) {
        if (children[i].pid > 0) {
            waitpid(children[i].pid, NULL, 0);
        }
    }
    if (wdt_fd >= 0) close(wdt_fd);
    return 0;
}
