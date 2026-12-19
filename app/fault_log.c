/**
 * @file fault_log.c
 */
#include "fault_log.h"
#include "crc.h"
#include <stddef.h>
#include <string.h>

#define FAULT_MAGIC 0xFA17C0DEu

static fault_record_t *s_rec;
static uint32_t s_uptime_s;

static uint32_t rec_crc(const fault_record_t *r)
{
    return crc16_ccitt(CRC16_INIT, r, offsetof(fault_record_t, crc));
}

static void seal(void)
{
    s_rec->crc = rec_crc(s_rec);
}

void fault_log_boot(reset_cause_t cause)
{
    s_rec = (fault_record_t *)bsp_noinit(sizeof(fault_record_t));

    if (cause == RESET_POWER_ON || s_rec->magic != FAULT_MAGIC || s_rec->crc != rec_crc(s_rec)) {
        memset(s_rec, 0, sizeof(*s_rec));
        s_rec->magic = FAULT_MAGIC;
    }
    s_rec->boot_count++;
    s_rec->reset_cause = (uint8_t)cause;
    seal();
}

void fault_log_set_uptime(uint32_t uptime_s)
{
    s_uptime_s = uptime_s;
}

void fault_log_record_hardfault(uint32_t pc, uint32_t lr, uint32_t cfsr, uint32_t hfsr, uint32_t bfar)
{
    if (s_rec == NULL) {
        return;
    }
    s_rec->fault_type = FAULT_HARDFAULT;
    s_rec->culprit = 0xFF;
    s_rec->pc = pc;
    s_rec->lr = lr;
    s_rec->cfsr = cfsr;
    s_rec->hfsr = hfsr;
    s_rec->bfar = bfar;
    s_rec->uptime_s = s_uptime_s;
    seal();
}

void fault_log_record(fault_type_t type, uint8_t culprit, uint32_t info)
{
    if (s_rec == NULL) {
        return;
    }
    s_rec->fault_type = (uint8_t)type;
    s_rec->culprit = culprit;
    s_rec->pc = info;
    s_rec->lr = 0;
    s_rec->cfsr = 0;
    s_rec->hfsr = 0;
    s_rec->bfar = 0;
    s_rec->uptime_s = s_uptime_s;
    seal();
}

void fault_log_get(fault_record_t *out)
{
    if (s_rec != NULL) {
        *out = *s_rec;
    } else {
        memset(out, 0, sizeof(*out));
    }
}

void fault_log_clear(void)
{
    if (s_rec == NULL) {
        return;
    }
    s_rec->fault_type = FAULT_NONE;
    s_rec->culprit = 0;
    s_rec->pc = s_rec->lr = s_rec->cfsr = s_rec->hfsr = s_rec->bfar = 0;
    s_rec->uptime_s = 0;
    seal();
}
