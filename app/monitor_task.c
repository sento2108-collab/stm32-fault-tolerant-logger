/**
 * @file monitor_task.c
 * @brief Highest-priority task: software supervisor in front of the IWDG.
 *
 * The IWDG is refreshed only when every supervised task has sent a heartbeat
 * within APP_HEARTBEAT_DEADLINE_MS. If one task hangs, MonitorTask records
 * which one in the .noinit fault log and deliberately stops refreshing; the
 * IWDG (clocked by the independent LSI oscillator) then resets the MCU even
 * if the scheduler itself is dead.
 */
#include "app.h"
#include "fault_log.h"

void monitor_task(void *arg)
{
    (void)arg;
    TickType_t wake = xTaskGetTickCount();
    uint32_t ticks_acc = 0;
    uint32_t loops = 0;
    bool starving = false;

    bsp_iwdg_start();
    bsp_log("[monitor] IWDG started, timeout %lu ms", (unsigned long)bsp_iwdg_timeout_ms());

    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(APP_MONITOR_PERIOD_MS));
        loops++;

        /* Uptime from accumulated ticks: immune to the 32-bit tick wrap. */
        ticks_acc += pdMS_TO_TICKS(APP_MONITOR_PERIOD_MS);
        if (ticks_acc >= configTICK_RATE_HZ) {
            ticks_acc -= configTICK_RATE_HZ;
            g_app.uptime_s++;
            fault_log_set_uptime(g_app.uptime_s);
        }

        int culprit = supervisor_check(&g_supervisor, (uint32_t)xTaskGetTickCount());
        if (culprit == SUPERVISOR_ALL_OK) {
            bsp_iwdg_refresh();
        } else if (!starving) {
            starving = true;
            fault_log_record(FAULT_WATCHDOG, (uint8_t)culprit, 0);
            bsp_log("[monitor] %s missed its heartbeat -> no more IWDG refresh, reset in <= %lu ms",
                    supervisor_name(&g_supervisor, (uint8_t)culprit),
                    (unsigned long)bsp_iwdg_timeout_ms());
        }

        if ((loops % 4u) == 0u) {
            bsp_led_toggle();                      /* 1 Hz "alive" blink */
        }
        if ((loops % 20u) == 0u) {                 /* every 5 s */
            for (unsigned i = 0; i < TASK_ID_COUNT; i++) {
                g_app.stack_free_words[i] = (uint16_t)uxTaskGetStackHighWaterMark(g_task[i]);
            }
        }
    }
}
