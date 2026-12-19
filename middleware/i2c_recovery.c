/**
 * @file i2c_recovery.c
 */
#include "i2c_recovery.h"
#include "common.h"

#define HALF_PERIOD_US 5u   /* 100 kHz */

int i2c_bus_recover(const i2c_recovery_io_t *io, uint8_t *clocks_used)
{
    uint8_t clocks = 0;

    if (io == NULL || io->scl_write == NULL || io->sda_write == NULL ||
        io->sda_read == NULL || io->delay_us == NULL) {
        return ERR_ARG;
    }

    io->sda_write(io->ctx, true);
    io->scl_write(io->ctx, true);
    io->delay_us(io->ctx, HALF_PERIOD_US);

    while (!io->sda_read(io->ctx) && clocks < I2C_RECOVERY_MAX_CLOCKS) {
        io->scl_write(io->ctx, false);
        io->delay_us(io->ctx, HALF_PERIOD_US);
        io->scl_write(io->ctx, true);
        io->delay_us(io->ctx, HALF_PERIOD_US);
        clocks++;
    }

    if (clocks_used != NULL) {
        *clocks_used = clocks;
    }
    if (!io->sda_read(io->ctx)) {
        return ERR_BUS;
    }

    /* STOP condition: SDA rises while SCL is high. */
    io->scl_write(io->ctx, false);
    io->delay_us(io->ctx, HALF_PERIOD_US);
    io->sda_write(io->ctx, false);
    io->delay_us(io->ctx, HALF_PERIOD_US);
    io->scl_write(io->ctx, true);
    io->delay_us(io->ctx, HALF_PERIOD_US);
    io->sda_write(io->ctx, true);
    io->delay_us(io->ctx, HALF_PERIOD_US);
    return ERR_OK;
}
