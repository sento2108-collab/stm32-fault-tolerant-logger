/**
 * @file app.h
 * @brief Objects shared between the four application tasks.
 *
 * Ownership rules (who writes what) keep locking minimal:
 *   - g_app counters: each field has one writer task; readers only need a
 *     consistent-enough snapshot (32-bit loads are atomic on Cortex-M3).
 *   - g_data_log / g_config_log: shared by StorageTask (append) and CliTask
 *     (dump, clear, config save) -> always accessed under g_flash_mutex.
 *   - samples flow SensorTask -> StorageTask through g_sample_queue (copy
 *     semantics, no shared buffer).
 */
#ifndef APP_H
#define APP_H

#include <stdint.h>
#include <stdbool.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "app_config.h"
#include "bsp.h"
#include "bus.h"
#include "log_store.h"
#include "supervisor.h"

typedef struct {
    uint32_t timestamp;      /* Unix time if synced (SET_TIME), else uptime */
    int16_t temp_centi_c;
    uint16_t rh_centi_pct;
} sample_t;

typedef struct {
    volatile uint32_t uptime_s;
    reset_cause_t reset_cause;
    uint16_t boot_count;
    volatile uint16_t interval_s;
    volatile uint32_t time_offset;
    volatile bool time_valid;

    volatile int16_t last_temp;
    volatile uint16_t last_rh;
    volatile uint32_t samples_taken;

    volatile uint32_t sensor_errors;     /* I2C timeout / NACK / bus error */
    volatile uint32_t sensor_crc_errors;
    volatile uint32_t bus_recoveries;
    volatile uint32_t recovery_failures;
    volatile uint32_t dropped_samples;   /* queue full */
    volatile uint32_t flash_errors;
    volatile uint32_t proto_crc_errors;

    volatile uint16_t stack_free_words[TASK_ID_COUNT];
    volatile bool storage_ready;
    volatile bool wdg_test_requested;
} app_state_t;

extern app_state_t g_app;
extern supervisor_t g_supervisor;
extern log_store_t g_data_log;
extern log_store_t g_config_log;
extern SemaphoreHandle_t g_flash_mutex;
extern QueueHandle_t g_sample_queue;
extern TaskHandle_t g_task[TASK_ID_COUNT];
extern const time_if_t g_time;

/** Create all RTOS objects and tasks, then start the scheduler. */
void app_start(void);

/** Called by each task once per loop iteration. */
void app_heartbeat(uint8_t task_id);

uint32_t app_timestamp(void);

/* Storage helpers used by CliTask (take g_flash_mutex internally). */
int storage_save_config(void);
int storage_clear_log(void);

/* Task entry points */
void sensor_task(void *arg);
void storage_task(void *arg);
void cli_task(void *arg);
void monitor_task(void *arg);

#endif /* APP_H */
