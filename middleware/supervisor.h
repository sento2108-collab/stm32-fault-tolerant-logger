/**
 * @file supervisor.h
 * @brief Task heartbeat supervisor that gates the independent watchdog.
 *
 * Refreshing the IWDG from a periodic timer or the idle task only proves that
 * *something* still runs. Here MonitorTask refreshes the IWDG only if every
 * registered task has checked in within its own deadline, so a single
 * deadlocked or starved task causes a hardware reset.
 *
 * Time is passed in explicitly (RTOS ticks on target) so the logic is
 * unit-testable without an RTOS.
 */
#ifndef SUPERVISOR_H
#define SUPERVISOR_H

#include <stdint.h>
#include <stdbool.h>

#define SUPERVISOR_MAX_TASKS 8u
#define SUPERVISOR_ALL_OK    (-1)

typedef struct {
    volatile uint32_t last_beat;  /* 32-bit aligned store: atomic on Cortex-M3 */
    uint32_t deadline;
    const char *name;
    bool used;
} supervisor_entry_t;

typedef struct {
    supervisor_entry_t entry[SUPERVISOR_MAX_TASKS];
} supervisor_t;

void supervisor_init(supervisor_t *sv);

/** @return 0 on success, ERR_ARG for a bad id / zero deadline. */
int supervisor_register(supervisor_t *sv, uint8_t id, const char *name,
                        uint32_t deadline, uint32_t now);

/** Called by each supervised task once per loop iteration. */
void supervisor_heartbeat(supervisor_t *sv, uint8_t id, uint32_t now);

/**
 * @return SUPERVISOR_ALL_OK if every task is within its deadline, otherwise
 *         the id of the most overdue task (the likely root cause when one
 *         task's hang starves others).
 */
int supervisor_check(const supervisor_t *sv, uint32_t now);

const char *supervisor_name(const supervisor_t *sv, uint8_t id);

#endif /* SUPERVISOR_H */
