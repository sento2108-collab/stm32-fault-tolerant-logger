/**
 * @file fault_log.h
 * @brief Post-mortem record kept in .noinit RAM across soft / watchdog resets.
 *
 * The startup code zeroes .bss but not .noinit, so a record written just
 * before NVIC_SystemReset() (HardFault) or before the IWDG fires is still
 * there on the next boot and can be read with GET_FAULT_INFO. After a power
 * cycle SRAM content is random: magic + CRC detect that and the record is
 * re-initialised.
 */
#ifndef FAULT_LOG_H
#define FAULT_LOG_H

#include <stdint.h>
#include "bsp.h"

typedef enum {
    FAULT_NONE = 0,
    FAULT_HARDFAULT,
    FAULT_WATCHDOG,        /* supervisor stopped feeding the IWDG */
    FAULT_STACK_OVERFLOW,
    FAULT_ASSERT,
} fault_type_t;

typedef struct {
    uint32_t magic;
    uint16_t boot_count;       /* boots since last power-on             */
    uint8_t reset_cause;       /* reset_cause_t of the current boot     */
    uint8_t fault_type;        /* fault_type_t of the last fault        */
    uint8_t culprit;           /* task id (watchdog / stack overflow)   */
    uint8_t reserved[3];
    uint32_t pc;               /* stacked PC (HardFault) or line (assert) */
    uint32_t lr;
    uint32_t cfsr;             /* SCB->CFSR: MMFSR | BFSR | UFSR        */
    uint32_t hfsr;             /* SCB->HFSR: FORCED / VECTTBL           */
    uint32_t bfar;
    uint32_t uptime_s;         /* uptime when the fault happened        */
    uint32_t crc;
} fault_record_t;

/** Validate / initialise the record and count this boot. */
void fault_log_boot(reset_cause_t cause);

/** Safe to call from the HardFault handler (no RTOS calls, no heap). */
void fault_log_record_hardfault(uint32_t pc, uint32_t lr, uint32_t cfsr,
                                uint32_t hfsr, uint32_t bfar);
void fault_log_record(fault_type_t type, uint8_t culprit, uint32_t info);
void fault_log_set_uptime(uint32_t uptime_s);

void fault_log_get(fault_record_t *out);
void fault_log_clear(void);

#endif /* FAULT_LOG_H */
