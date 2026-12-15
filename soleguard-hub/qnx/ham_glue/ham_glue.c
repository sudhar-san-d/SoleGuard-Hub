/*
 * ham_glue.c - QNX High Availability Manager (HAM) integration glue
 *
 * Guarded by -DUSE_HAM (<ha/ham.h>). When compiled without -DUSE_HAM,
 * provides no-op stubs so host builds succeed cleanly.
 */

#include <stdio.h>

#ifdef USE_HAM
#include <ha/ham.h>

int sg_ham_register(const char *entity_name, const char *restart_cmd)
{
    if (ham_connect(0) != 0) {
        perror("ham_connect");
        return -1;
    }

    ham_entity_t *eh = ham_attach_self(entity_name, 0, 0, 0, 0);
    if (!eh) {
        perror("ham_attach_self");
        ham_disconnect(0);
        return -1;
    }

    ham_condition_t *ch = ham_condition(eh, CONDDEATH, "on_death", 0);
    if (ch) {
        (void)ham_action_restart(ch, "restart_self", restart_cmd, 0);
    }

    return 0;
}

void sg_ham_disconnect(void)
{
    ham_disconnect(0);
}

#else

int sg_ham_register(const char *entity_name, const char *restart_cmd)
{
    (void)entity_name;
    (void)restart_cmd;
    return 0;
}

void sg_ham_disconnect(void)
{
}

#endif /* USE_HAM */
