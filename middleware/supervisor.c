/**
 * @file supervisor.c
 */
#include "supervisor.h"
#include "common.h"
#include <string.h>

void supervisor_init(supervisor_t *sv)
{
    memset(sv, 0, sizeof(*sv));
}

int supervisor_register(supervisor_t *sv, uint8_t id, const char *name,
                        uint32_t deadline, uint32_t now)
{
    if (sv == NULL || id >= SUPERVISOR_MAX_TASKS || deadline == 0u) {
        return ERR_ARG;
    }
    sv->entry[id].name = name;
    sv->entry[id].deadline = deadline;
    sv->entry[id].last_beat = now;
    sv->entry[id].used = true;
    return ERR_OK;
}

void supervisor_heartbeat(supervisor_t *sv, uint8_t id, uint32_t now)
{
    if (id < SUPERVISOR_MAX_TASKS) {
        sv->entry[id].last_beat = now;
    }
}

int supervisor_check(const supervisor_t *sv, uint32_t now)
{
    int worst = SUPERVISOR_ALL_OK;
    uint32_t worst_overdue = 0;

    for (uint8_t i = 0; i < SUPERVISOR_MAX_TASKS; i++) {
        const supervisor_entry_t *e = &sv->entry[i];
        if (!e->used) {
            continue;
        }
        uint32_t age = now - e->last_beat;          /* wrap-safe (unsigned) */
        if (age > e->deadline) {
            uint32_t overdue = age - e->deadline;
            if (worst == SUPERVISOR_ALL_OK || overdue > worst_overdue) {
                worst = i;
                worst_overdue = overdue;
            }
        }
    }
    return worst;
}

const char *supervisor_name(const supervisor_t *sv, uint8_t id)
{
    if (id >= SUPERVISOR_MAX_TASKS || !sv->entry[id].used || sv->entry[id].name == NULL) {
        return "?";
    }
    return sv->entry[id].name;
}
