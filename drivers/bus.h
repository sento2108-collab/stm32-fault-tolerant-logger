/**
 * @file bus.h
 * @brief Bus abstractions implemented by the BSP (STM32 registers or simulator).
 *
 * Device drivers (sht31, w25q) only talk to these function tables, so the very
 * same driver code runs on the Blue Pill and inside the host simulator.
 */
#ifndef BUS_H
#define BUS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/** I2C master. Functions return 0 or a negative ERR_* code. */
typedef struct {
    int (*write)(void *ctx, uint8_t addr7, const uint8_t *data, size_t len);
    int (*read)(void *ctx, uint8_t addr7, uint8_t *data, size_t len);
    void *ctx;
} i2c_bus_t;

/** SPI master with software-controlled chip select. */
typedef struct {
    void (*select)(void *ctx, bool active);
    int (*transfer)(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len); /* tx or rx may be NULL */
    void *ctx;
} spi_dev_t;

/** Time services (RTOS-aware delay so long waits yield the CPU). */
typedef struct {
    uint32_t (*millis)(void);
    void (*sleep_ms)(uint32_t ms);
} time_if_t;

#endif /* BUS_H */
