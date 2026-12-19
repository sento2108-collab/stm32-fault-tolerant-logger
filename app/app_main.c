/**
 * @file app_main.c
 * @brief Static creation of all RTOS objects.
 *
 * configSUPPORT_DYNAMIC_ALLOCATION = 0: every TCB, stack and queue lives in
 * .bss, so the RAM budget is fixed at link time (arm-none-eabi-size shows it)
 * and there is no heap fragmentation or allocation failure at runtime.
 */
#include "app.h"
#include "fault_log.h"
#include <string.h>

app_state_t g_app;
supervisor_t g_supervisor;
log_store_t g_data_log;
log_store_t g_config_log;
SemaphoreHandle_t g_flash_mutex;
QueueHandle_t g_sample_queue;
TaskHandle_t g_task[TASK_ID_COUNT];

static StaticSemaphore_t s_flash_mutex_buf;
static StaticQueue_t s_queue_buf;
static uint8_t s_queue_storage[APP_SAMPLE_QUEUE_LEN * sizeof(sample_t)];

static StaticTask_t s_tcb[TASK_ID_COUNT];
static StackType_t s_stack_sensor[APP_STACK_SENSOR];
static StackType_t s_stack_storage[APP_STACK_STORAGE];
static StackType_t s_stack_cli[APP_STACK_CLI];
static StackType_t s_stack_monitor[APP_STACK_MONITOR];

static uint32_t time_millis(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* vTaskDelay(n) ends n ticks after the *current* tick began, so it can be
 * up to one tick short. +1 guarantees "at least ms" (the SHT31 needs its
 * full conversion time or it NACKs the read). */
static void time_sleep(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1u);
}

const time_if_t g_time = { time_millis, time_sleep };

void app_heartbeat(uint8_t task_id)
{
    supervisor_heartbeat(&g_supervisor, task_id, (uint32_t)xTaskGetTickCount());
}

uint32_t app_timestamp(void)
{
    return g_app.time_valid ? g_app.time_offset + g_app.uptime_s : g_app.uptime_s;
}

void app_start(void)
{
    memset(&g_app, 0, sizeof(g_app));
    g_app.reset_cause = bsp_reset_cause();
    g_app.interval_s = APP_DEFAULT_INTERVAL_S;

    fault_log_boot(g_app.reset_cause);
    fault_record_t rec;
    fault_log_get(&rec);
    g_app.boot_count = rec.boot_count;

    g_flash_mutex = xSemaphoreCreateMutexStatic(&s_flash_mutex_buf);
    g_sample_queue = xQueueCreateStatic(APP_SAMPLE_QUEUE_LEN, sizeof(sample_t),
                                        s_queue_storage, &s_queue_buf);
    configASSERT(g_flash_mutex != NULL && g_sample_queue != NULL);

    supervisor_init(&g_supervisor);
    const uint32_t deadline = pdMS_TO_TICKS(APP_HEARTBEAT_DEADLINE_MS);
    const uint32_t now = (uint32_t)xTaskGetTickCount();
    (void)supervisor_register(&g_supervisor, TASK_ID_SENSOR, "SensorTask", deadline, now);
    (void)supervisor_register(&g_supervisor, TASK_ID_STORAGE, "StorageTask", deadline, now);
    (void)supervisor_register(&g_supervisor, TASK_ID_CLI, "CliTask", deadline, now);

    g_task[TASK_ID_SENSOR] = xTaskCreateStatic(sensor_task, "Sensor", APP_STACK_SENSOR, NULL,
                                               APP_PRIO_SENSOR, s_stack_sensor, &s_tcb[TASK_ID_SENSOR]);
    g_task[TASK_ID_STORAGE] = xTaskCreateStatic(storage_task, "Storage", APP_STACK_STORAGE, NULL,
                                                APP_PRIO_STORAGE, s_stack_storage, &s_tcb[TASK_ID_STORAGE]);
    g_task[TASK_ID_CLI] = xTaskCreateStatic(cli_task, "Cli", APP_STACK_CLI, NULL,
                                            APP_PRIO_CLI, s_stack_cli, &s_tcb[TASK_ID_CLI]);
    g_task[TASK_ID_MONITOR] = xTaskCreateStatic(monitor_task, "Monitor", APP_STACK_MONITOR, NULL,
                                                APP_PRIO_MONITOR, s_stack_monitor, &s_tcb[TASK_ID_MONITOR]);

    bsp_log("[boot] reset cause=%d boot#%u", (int)g_app.reset_cause, (unsigned)g_app.boot_count);
    vTaskStartScheduler();

    /* Only reached if the idle task could not be created. */
    for (;;) {
    }
}
