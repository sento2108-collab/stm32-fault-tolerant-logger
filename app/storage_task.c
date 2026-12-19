/**
 * @file storage_task.c
 * @brief Owns the W25Q32: mounts the data log and config journal, appends
 *        samples from the queue.
 *
 * Config journal payload (8 bytes): u32 clear_floor, u16 interval_s, u16 rsvd.
 * Storing settings as an append-only journal reuses the power-fail-safe log
 * code instead of a fragile read-modify-erase-write of one config sector.
 */
#include "app.h"
#include "w25q.h"
#include "common.h"

static w25q_t s_flash;

static void encode_sample(const sample_t *s, uint8_t p[LOG_PAYLOAD_SIZE])
{
    put_u32le(&p[0], s->timestamp);
    put_u16le(&p[4], (uint16_t)s->temp_centi_c);
    put_u16le(&p[6], s->rh_centi_pct);
}

static void load_config(void)
{
    uint32_t seq;
    uint8_t p[LOG_PAYLOAD_SIZE];

    if (log_store_latest(&g_config_log, &seq, p) == ERR_OK) {
        uint16_t interval = get_u16le(&p[4]);
        if (interval >= APP_MIN_INTERVAL_S && interval <= APP_MAX_INTERVAL_S) {
            g_app.interval_s = interval;
        }
        log_store_set_floor(&g_data_log, get_u32le(&p[0]));
    }
}

int storage_save_config(void)
{
    uint8_t p[LOG_PAYLOAD_SIZE] = { 0 };
    int rc;

    if (!g_app.storage_ready) {
        return ERR_STATE;
    }
    xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
    put_u32le(&p[0], g_data_log.floor_seq);
    put_u16le(&p[4], g_app.interval_s);
    rc = log_store_append(&g_config_log, p, NULL);
    xSemaphoreGive(g_flash_mutex);
    return rc;
}

int storage_clear_log(void)
{
    if (!g_app.storage_ready) {
        return ERR_STATE;
    }
    xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
    uint32_t old_floor = g_data_log.floor_seq;
    log_store_set_floor(&g_data_log, g_data_log.next_seq);
    xSemaphoreGive(g_flash_mutex);

    int rc = storage_save_config();   /* persist the marker */
    if (rc != ERR_OK) {
        xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
        log_store_set_floor(&g_data_log, old_floor);
        xSemaphoreGive(g_flash_mutex);
    }
    return rc;
}

static int storage_mount(void)
{
    int rc = w25q_init(&s_flash, bsp_flash_spi(), &g_time);
    if (rc != ERR_OK) {
        return rc;
    }
    rc = log_store_init(&g_config_log, &s_flash.flash, APP_CONFIG_BASE, APP_CONFIG_SECTORS,
                        APP_CONFIG_MAGIC);
    if (rc == ERR_OK) {
        rc = log_store_init(&g_data_log, &s_flash.flash, APP_DATA_BASE, APP_DATA_SECTORS,
                            APP_DATA_MAGIC);
    }
    if (rc == ERR_OK) {
        rc = log_store_mount(&g_config_log);
    }
    if (rc == ERR_OK) {
        rc = log_store_mount(&g_data_log);
    }
    if (rc == ERR_OK) {
        load_config();
    }
    return rc;
}

void storage_task(void *arg)
{
    (void)arg;

    for (;;) {
        app_heartbeat(TASK_ID_STORAGE);
        xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
        int rc = storage_mount();
        xSemaphoreGive(g_flash_mutex);
        if (rc == ERR_OK) {
            break;
        }
        g_app.flash_errors++;
        bsp_log("[storage] flash init/mount failed (%d), retrying", rc);
        vTaskDelay(pdMS_TO_TICKS(APP_TASK_WAKE_MS));
    }

    g_app.storage_ready = true;
    xTaskNotify(g_task[TASK_ID_SENSOR], 1u, eSetBits);   /* apply stored interval */
    bsp_log("[storage] mounted: %lu records, next seq %lu, interval %u s, torn slots skipped %lu",
            (unsigned long)log_store_count(&g_data_log), (unsigned long)g_data_log.next_seq,
            (unsigned)g_app.interval_s, (unsigned long)g_data_log.stats.corrupt_skipped);

    for (;;) {
        sample_t s;
        BaseType_t got = xQueueReceive(g_sample_queue, &s, pdMS_TO_TICKS(APP_TASK_WAKE_MS));
        app_heartbeat(TASK_ID_STORAGE);
        if (got != pdTRUE) {
            continue;
        }

        uint8_t p[LOG_PAYLOAD_SIZE];
        uint32_t seq = 0;
        encode_sample(&s, p);
        xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
        int rc = log_store_append(&g_data_log, p, &seq);
        xSemaphoreGive(g_flash_mutex);

        if (rc != ERR_OK) {
            g_app.flash_errors++;
            bsp_log("[storage] append failed (%d)", rc);
        } else {
            bsp_log("[storage] #%lu  T=%d.%02d C  RH=%u.%02u %%", (unsigned long)seq,
                    s.temp_centi_c / 100, (s.temp_centi_c < 0 ? -s.temp_centi_c : s.temp_centi_c) % 100,
                    s.rh_centi_pct / 100u, s.rh_centi_pct % 100u);
        }
    }
}
