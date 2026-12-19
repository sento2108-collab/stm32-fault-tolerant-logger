/**
 * @file cli_task.c
 * @brief Command interface: UART bytes -> frame parser -> command handlers.
 *
 * RX path (no polling): USART1 RX DMA (circular) -> IDLE-line / half / full
 * transfer interrupt -> ISR copies new bytes into a lock-free ring buffer ->
 * task notification wakes this task -> bytes fed to the frame parser.
 */
#include "app.h"
#include "fault_log.h"
#include "protocol.h"
#include "common.h"
#include <string.h>

static proto_parser_t s_parser;
static uint8_t s_tx[PROTO_MAX_FRAME];

static void send_frame(uint8_t cmd, uint8_t seq, const uint8_t *payload, uint8_t len)
{
    proto_frame_t f = { .cmd = cmd, .seq = seq, .len = len };
    if (len > 0u) {
        memcpy(f.payload, payload, len);
    }
    size_t n = proto_encode(&f, s_tx, sizeof(s_tx));
    if (n > 0u) {
        (void)bsp_uart_write(s_tx, n);
    }
}

static void reply_status(const proto_frame_t *req, uint8_t status)
{
    send_frame(req->cmd | PROTO_RESP_FLAG, req->seq, &status, 1);
}

static void cmd_ping(const proto_frame_t *req)
{
    uint8_t p[4] = { PROTO_ST_OK, APP_PROTOCOL_VERSION, APP_FW_VERSION_MAJOR, APP_FW_VERSION_MINOR };
    send_frame(req->cmd | PROTO_RESP_FLAG, req->seq, p, sizeof(p));
}

static void cmd_get_status(const proto_frame_t *req)
{
    uint8_t p[48] = { 0 };
    uint32_t count = 0, next_seq = 0, corrupt = 0;

    if (g_app.storage_ready) {
        xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
        count = log_store_count(&g_data_log);
        next_seq = g_data_log.next_seq;
        corrupt = g_data_log.stats.corrupt_skipped;
        xSemaphoreGive(g_flash_mutex);
    }

    p[0] = PROTO_ST_OK;
    put_u32le(&p[1], g_app.uptime_s);
    p[5] = (uint8_t)g_app.reset_cause;
    put_u16le(&p[6], g_app.boot_count);
    put_u16le(&p[8], g_app.interval_s);
    put_u32le(&p[10], count);
    put_u32le(&p[14], next_seq);
    put_u16le(&p[18], (uint16_t)g_app.last_temp);
    put_u16le(&p[20], g_app.last_rh);
    put_u16le(&p[22], (uint16_t)g_app.sensor_errors);
    put_u16le(&p[24], (uint16_t)g_app.sensor_crc_errors);
    put_u16le(&p[26], (uint16_t)g_app.bus_recoveries);
    put_u16le(&p[28], (uint16_t)g_app.proto_crc_errors);
    put_u16le(&p[30], (uint16_t)corrupt);
    put_u16le(&p[32], (uint16_t)g_app.dropped_samples);
    for (unsigned i = 0; i < TASK_ID_COUNT; i++) {
        put_u16le(&p[34 + 2 * i], g_app.stack_free_words[i]);
    }
    p[42] = g_app.storage_ready ? 1u : 0u;
    p[43] = g_app.time_valid ? 1u : 0u;
    put_u32le(&p[44], g_app.samples_taken);
    send_frame(req->cmd | PROTO_RESP_FLAG, req->seq, p, sizeof(p));
}

static void cmd_set_interval(const proto_frame_t *req)
{
    if (req->len != 2u) {
        reply_status(req, PROTO_ST_ERR_LEN);
        return;
    }
    uint16_t v = get_u16le(req->payload);
    if (v < APP_MIN_INTERVAL_S || v > APP_MAX_INTERVAL_S) {
        reply_status(req, PROTO_ST_ERR_ARG);
        return;
    }
    g_app.interval_s = v;
    xTaskNotify(g_task[TASK_ID_SENSOR], 1u, eSetBits);
    int rc = storage_save_config();
    reply_status(req, rc == ERR_OK ? PROTO_ST_OK : PROTO_ST_ERR_STORAGE);
}

static void cmd_dump_log(const proto_frame_t *req)
{
    if (req->len != 2u) {
        reply_status(req, PROTO_ST_ERR_LEN);
        return;
    }
    if (!g_app.storage_ready) {
        reply_status(req, PROTO_ST_ERR_STORAGE);
        return;
    }
    uint16_t want = get_u16le(req->payload);
    if (want == 0u || want > APP_DUMP_MAX) {
        want = APP_DUMP_MAX;
    }

    log_iter_t it;
    uint16_t sent = 0;
    xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
    log_store_iter_newest(&g_data_log, &it);
    xSemaphoreGive(g_flash_mutex);

    while (sent < want) {
        uint32_t seq;
        uint8_t rec[LOG_PAYLOAD_SIZE];
        /* Lock per record, not for the whole dump: a 4096-record dump takes
         * ~7 s at 115200 Bd and must not block StorageTask that long.     */
        xSemaphoreTake(g_flash_mutex, portMAX_DELAY);
        int rc = log_store_iter_prev(&g_data_log, &it, &seq, rec);
        xSemaphoreGive(g_flash_mutex);
        if (rc != 1) {
            break;
        }
        uint8_t p[1 + 4 + LOG_PAYLOAD_SIZE];
        p[0] = PROTO_ST_DATA;
        put_u32le(&p[1], seq);
        memcpy(&p[5], rec, LOG_PAYLOAD_SIZE);
        send_frame(req->cmd | PROTO_RESP_FLAG, req->seq, p, sizeof(p));
        sent++;
        app_heartbeat(TASK_ID_CLI);               /* long dumps are not a hang */
    }

    uint8_t end[3] = { PROTO_ST_OK };
    put_u16le(&end[1], sent);
    send_frame(req->cmd | PROTO_RESP_FLAG, req->seq, end, sizeof(end));
}

static void cmd_get_fault_info(const proto_frame_t *req)
{
    fault_record_t r;
    uint8_t p[32];
    fault_log_get(&r);
    p[0] = PROTO_ST_OK;
    p[1] = r.fault_type;
    p[2] = r.reset_cause;
    p[3] = r.culprit;
    put_u32le(&p[4], r.pc);
    put_u32le(&p[8], r.lr);
    put_u32le(&p[12], r.cfsr);
    put_u32le(&p[16], r.hfsr);
    put_u32le(&p[20], r.bfar);
    put_u32le(&p[24], r.uptime_s);
    put_u16le(&p[28], r.boot_count);
    put_u16le(&p[30], 0);
    send_frame(req->cmd | PROTO_RESP_FLAG, req->seq, p, sizeof(p));
}

static void handle_frame(const proto_frame_t *req)
{
    switch (req->cmd) {
    case PROTO_CMD_PING:
        cmd_ping(req);
        break;
    case PROTO_CMD_GET_STATUS:
        cmd_get_status(req);
        break;
    case PROTO_CMD_SET_INTERVAL:
        cmd_set_interval(req);
        break;
    case PROTO_CMD_DUMP_LOG:
        cmd_dump_log(req);
        break;
    case PROTO_CMD_CLEAR_LOG:
        reply_status(req, storage_clear_log() == ERR_OK ? PROTO_ST_OK : PROTO_ST_ERR_STORAGE);
        break;
    case PROTO_CMD_FORCE_WDG_TEST:
        reply_status(req, PROTO_ST_OK);
        g_app.wdg_test_requested = true;
        break;
    case PROTO_CMD_GET_FAULT_INFO:
        cmd_get_fault_info(req);
        break;
    case PROTO_CMD_SET_TIME:
        if (req->len != 4u) {
            reply_status(req, PROTO_ST_ERR_LEN);
            break;
        }
        g_app.time_offset = get_u32le(req->payload) - g_app.uptime_s;
        g_app.time_valid = true;
        reply_status(req, PROTO_ST_OK);
        break;
    case PROTO_CMD_FORCE_FAULT:
        reply_status(req, PROTO_ST_OK);
        vTaskDelay(pdMS_TO_TICKS(20));            /* let the reply leave the UART */
        bsp_force_hardfault();
        break;
    case PROTO_CMD_CLEAR_FAULT:
        fault_log_clear();
        reply_status(req, PROTO_ST_OK);
        break;
    default:
        reply_status(req, PROTO_ST_ERR_UNKNOWN);
        break;
    }
}

void cli_task(void *arg)
{
    (void)arg;
    uint8_t buf[64];
    TickType_t last_rx = xTaskGetTickCount();

    proto_parser_reset(&s_parser);
    bsp_uart_start(xTaskGetCurrentTaskHandle());

    for (;;) {
        app_heartbeat(TASK_ID_CLI);
        (void)bsp_uart_wait_rx(APP_TASK_WAKE_MS);

        size_t n = bsp_uart_read(buf, sizeof(buf));
        TickType_t now = xTaskGetTickCount();
        if (n == 0u) {
            if (proto_parser_busy(&s_parser) &&
                (now - last_rx) > pdMS_TO_TICKS(APP_UART_FRAME_TIMEOUT_MS)) {
                proto_parser_reset(&s_parser);    /* sender died mid-frame */
            }
            continue;
        }
        last_rx = now;

        for (size_t i = 0; i < n; i++) {
            proto_frame_t frame;
            proto_parse_result_t r = proto_parser_feed(&s_parser, buf[i], &frame);
            if (r == PROTO_PARSE_FRAME) {
                handle_frame(&frame);
            } else if (r == PROTO_PARSE_ERR_CRC || r == PROTO_PARSE_ERR_LEN) {
                g_app.proto_crc_errors++;
                uint8_t st = (r == PROTO_PARSE_ERR_CRC) ? PROTO_ST_ERR_CRC : PROTO_ST_ERR_LEN;
                send_frame(PROTO_CMD_NACK, 0, &st, 1);
                bsp_log("[cli] bad frame (%s) -> NACK", r == PROTO_PARSE_ERR_CRC ? "CRC" : "LEN");
            }
        }
    }
}
