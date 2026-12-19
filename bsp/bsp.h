/**
 * @file bsp.h
 * @brief Board support interface. Two implementations:
 *   bsp/stm32f103/  register-level drivers for the Blue Pill (STM32F103C8T6)
 *   bsp/host/       simulator: virtual SHT31 + W25Q32, UART on a pseudo-terminal
 *
 * Everything above this line (app/, middleware/, drivers/) is identical in
 * both builds.
 */
#ifndef BSP_H
#define BSP_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "bus.h"

typedef enum {
    RESET_POWER_ON = 0,
    RESET_PIN,
    RESET_SOFTWARE,      /* NVIC_SystemReset, e.g. after a HardFault */
    RESET_IWDG,
    RESET_WWDG,
    RESET_LOW_POWER,
    RESET_UNKNOWN,
} reset_cause_t;

/** Clocks, GPIO and peripherals. Called once before the scheduler starts. */
void bsp_init(void);

/** Reset cause latched at boot (RCC_CSR on target). */
reset_cause_t bsp_reset_cause(void);

/* --- I2C1: SHT31 ---------------------------------------------------------- */
const i2c_bus_t *bsp_i2c(void);
/** Bus-clear sequence (9 SCL clocks + STOP) and peripheral re-init. */
int bsp_i2c_recover(uint8_t *clocks_used);

/* --- SPI1: W25Q32 --------------------------------------------------------- */
const spi_dev_t *bsp_flash_spi(void);

/* --- USART1: DMA circular RX + IDLE line, DMA TX -------------------------- */
/** Enable RX; the IDLE/DMA ISR will notify @p rx_task (FreeRTOS TaskHandle_t). */
void bsp_uart_start(void *rx_task);
/** Block until RX data arrives or @p timeout_ms expires. @return true if data. */
bool bsp_uart_wait_rx(uint32_t timeout_ms);
size_t bsp_uart_read(uint8_t *buf, size_t max);
/** Transmit and wait for completion. */
int bsp_uart_write(const uint8_t *data, size_t len);
uint32_t bsp_uart_rx_overflows(void);

/* --- Watchdog, reset, faults ---------------------------------------------- */
void bsp_iwdg_start(void);
void bsp_iwdg_refresh(void);
uint32_t bsp_iwdg_timeout_ms(void);

/** RAM that survives a soft/watchdog reset but not a power cycle. */
void *bsp_noinit(size_t size);

__attribute__((noreturn)) void bsp_system_reset(void);
/** Deliberately execute an invalid instruction address (test hook). */
void bsp_force_hardfault(void);

/* --- Misc ----------------------------------------------------------------- */
void bsp_led_toggle(void);
void bsp_delay_us(uint32_t us);
/** Called from the idle task: WFI (sleep mode) until the next interrupt. */
void bsp_idle(void);
/** Debug log. Simulator: stderr. Target: compiled out (UART carries the protocol). */
void bsp_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* BSP_H */
