/**
 * @file sim.h
 * @brief Host simulator internals.
 *
 * Process model:
 *   board process (sim_board.c)  = the PCB: power, pseudo-terminal, flash chip
 *     |  fork() per boot
 *     +-- MCU process (bsp_host.c + the unmodified firmware) = one power-on
 *
 * A reset is the MCU process exiting with a code that tells the board why;
 * the board then boots a new MCU process. State that survives:
 *   - external flash: a memory-mapped 4 MB file (survives everything)
 *   - .noinit RAM:    shared memory, kept on soft/IWDG reset, randomised on
 *                     power loss (like real SRAM)
 *   - the UART:       the board owns the pty, so a connected PC tool stays
 *                     connected across MCU resets
 */
#ifndef SIM_H
#define SIM_H

#include <stdint.h>
#include <stdbool.h>

#define SIM_NOINIT_SIZE        256
#define SIM_FLASH_SIZE         (4u * 1024u * 1024u)

#define SIM_EXIT_SOFT_RESET    40   /* NVIC_SystemReset equivalent       */
#define SIM_EXIT_IWDG          41   /* independent watchdog expired      */
#define SIM_EXIT_POWER_CUT     42   /* injected brown-out during a write */

/* Shared between board and MCU process (mmap MAP_SHARED). */
typedef struct {
    uint8_t noinit[SIM_NOINIT_SIZE];
    volatile int reset_cause;          /* reset_cause_t for the next boot   */

    /* Fault injection, set by the board console, consumed by the models. */
    volatile int sda_stuck_clocks;     /* >0: SHT31 holds SDA low until N SCL clocks; 99 = forever */
    volatile int sht_crc_errors;       /* corrupt the CRC of the next N readings */
    volatile int sht_absent;           /* sensor NACKs everything */
    volatile int flash_cut_write;      /* power dies half-way through the next page program */
    volatile int flash_cut_erase;      /* power dies half-way through the next sector erase */
} sim_shared_t;

/* Entry point of the MCU process (never returns). */
void sim_mcu_run(sim_shared_t *shared, int uart_fd, const char *flash_path);

/* Models */
void sim_sht31_init(sim_shared_t *shared);
int sim_sht31_i2c_write(uint8_t addr, const uint8_t *data, unsigned len);
int sim_sht31_i2c_read(uint8_t addr, uint8_t *data, unsigned len);
void sim_sht31_scl(bool high);
bool sim_sht31_sda(void);

int sim_w25q_open(sim_shared_t *shared, const char *path);
void sim_w25q_select(bool active);
uint8_t sim_w25q_xfer_byte(uint8_t in);

uint32_t sim_millis(void);

#endif /* SIM_H */
