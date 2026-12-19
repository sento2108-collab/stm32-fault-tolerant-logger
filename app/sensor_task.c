/**
 * @file sensor_task.c
 * @brief Periodic SHT31 sampling with retry, CRC check and I2C bus recovery.
 *
 * The task wakes every APP_TASK_WAKE_MS even with a 1 h interval so that it
 * can keep sending heartbeats; a sample is only taken when it is due.
 * SET_INTERVAL notifies the task so a new interval applies immediately.
 */
#include "app.h"
#include "sht31.h"
#include "common.h"

static sht31_t s_sensor;
static StaticSemaphore_t s_never_given_buf;

static int measure_with_recovery(sht31_sample_t *s)
{
    int rc = sht31_measure(&s_sensor, s);

    if (rc == ERR_CRC) {
        g_app.sensor_crc_errors++;
        rc = sht31_measure(&s_sensor, s);          /* noise: one retry */
        if (rc == ERR_CRC) {
            g_app.sensor_crc_errors++;
        }
    } else if (rc != ERR_OK) {
        /* Timeout / NACK / busy bus: the classic "slave holds SDA after an
         * MCU reset" case. Clock the bus free, re-init I2C, retry once.   */
        g_app.sensor_errors++;
        uint8_t clocks = 0;
        int rrc = bsp_i2c_recover(&clocks);
        if (rrc == ERR_OK) {
            g_app.bus_recoveries++;
            bsp_log("[sensor] I2C error %d -> bus recovered with %u clocks", rc, clocks);
            rc = sht31_measure(&s_sensor, s);
        } else {
            g_app.recovery_failures++;
            bsp_log("[sensor] I2C error %d -> bus recovery FAILED (SDA stuck low)", rc);
        }
        if (rc != ERR_OK && rc != ERR_CRC) {
            g_app.sensor_errors++;
        }
    }
    return rc;
}

void sensor_task(void *arg)
{
    (void)arg;
    SemaphoreHandle_t never_given = xSemaphoreCreateBinaryStatic(&s_never_given_buf);

    if (sht31_init(&s_sensor, bsp_i2c(), &g_time, SHT31_ADDR_DEFAULT) != ERR_OK) {
        configASSERT(0);
    }

    TickType_t next_due = xTaskGetTickCount();     /* first sample right away */
    TickType_t last_sample = next_due;
    uint16_t interval = g_app.interval_s;

    for (;;) {
        app_heartbeat(TASK_ID_SENSOR);

        if (g_app.wdg_test_requested) {
            /* FORCE_WDG_TEST: simulate a deadlock (waiting on a lock that is
             * never released). No more heartbeats -> MonitorTask stops
             * feeding the IWDG -> hardware reset ~2 s later.               */
            bsp_log("[sensor] FORCE_WDG_TEST: blocking forever on a semaphore");
            (void)xSemaphoreTake(never_given, portMAX_DELAY);
        }

        /* Sleep until the next sample is due, but never longer than the
         * heartbeat period. A notification means "interval changed".      */
        TickType_t now = xTaskGetTickCount();
        int32_t until_due = (int32_t)(next_due - now);
        TickType_t wait = pdMS_TO_TICKS(APP_TASK_WAKE_MS);
        if (until_due <= 0) {
            wait = 0;
        } else if ((TickType_t)until_due < wait) {
            wait = (TickType_t)until_due;
        }
        uint32_t notified = 0;
        if (xTaskNotifyWait(0, UINT32_MAX, &notified, wait) == pdTRUE &&
            g_app.interval_s != interval) {
            /* New interval counts from the last sample (no burst of samples
             * when StorageTask loads the saved interval right after boot). */
            interval = g_app.interval_s;
            next_due = last_sample + pdMS_TO_TICKS((uint32_t)interval * 1000u);
        }

        now = xTaskGetTickCount();
        if ((int32_t)(now - next_due) < 0) {
            continue;
        }
        const TickType_t period = pdMS_TO_TICKS((uint32_t)interval * 1000u);
        last_sample = now;
        next_due += period;                         /* drift-free schedule */
        if ((int32_t)(now - next_due) >= 0) {
            next_due = now + period;                /* fell behind (e.g. long recovery) */
        }

        sht31_sample_t m;
        if (measure_with_recovery(&m) != ERR_OK) {
            continue;
        }
        g_app.last_temp = m.temp_centi_c;
        g_app.last_rh = m.rh_centi_pct;
        g_app.samples_taken++;

        sample_t s = { app_timestamp(), m.temp_centi_c, m.rh_centi_pct };
        if (xQueueSend(g_sample_queue, &s, 0) != pdTRUE) {
            g_app.dropped_samples++;               /* storage stalled; never block here */
        }
    }
}
