/**
 * @file i2c_recovery.h
 * @brief I2C bus recovery (NXP UM10204 rev.7, section 3.1.16 "Bus clear").
 *
 * If the MCU resets in the middle of a read, the slave may still be driving
 * SDA low while it waits for clocks to finish its byte. The I2C peripheral
 * then sees a permanently busy bus. Recovery: drive SCL manually as a GPIO and
 * clock up to 9 pulses until the slave releases SDA, then issue a STOP.
 *
 * The algorithm is hardware-independent; the BSP supplies pin accessors.
 */
#ifndef I2C_RECOVERY_H
#define I2C_RECOVERY_H

#include <stdint.h>
#include <stdbool.h>

#define I2C_RECOVERY_MAX_CLOCKS 9u

typedef struct {
    void (*scl_write)(void *ctx, bool high);   /* open-drain: high = release */
    void (*sda_write)(void *ctx, bool high);
    bool (*sda_read)(void *ctx);
    void (*delay_us)(void *ctx, uint32_t us);
    void *ctx;
} i2c_recovery_io_t;

/**
 * @param clocks_used optional, receives the number of SCL pulses issued.
 * @return 0 if SDA is released and a STOP was generated, ERR_BUS if SDA is
 *         still held low after 9 clocks (hardware fault, e.g. shorted line).
 */
int i2c_bus_recover(const i2c_recovery_io_t *io, uint8_t *clocks_used);

#endif /* I2C_RECOVERY_H */
