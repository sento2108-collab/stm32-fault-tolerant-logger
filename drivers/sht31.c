/**
 * @file sht31.c
 */
#include "sht31.h"
#include "common.h"
#include "crc.h"

#define CMD_MEAS_HIGH_NOSTRETCH 0x2400u
#define CMD_SOFT_RESET          0x30A2u

static int send_cmd(sht31_t *dev, uint16_t cmd)
{
    uint8_t buf[2] = { (uint8_t)(cmd >> 8), (uint8_t)cmd };
    return dev->bus->write(dev->bus->ctx, dev->addr, buf, sizeof(buf));
}

int sht31_init(sht31_t *dev, const i2c_bus_t *bus, const time_if_t *time, uint8_t addr)
{
    if (dev == NULL || bus == NULL || time == NULL) {
        return ERR_ARG;
    }
    dev->bus = bus;
    dev->time = time;
    dev->addr = addr;
    return ERR_OK;
}

int16_t sht31_raw_to_centi_c(uint16_t raw)
{
    /* T = -45 + 175 * raw / 65535  ->  in 0.01 degC: -4500 + 17500*raw/65535.
     * 17500 * 65535 = 1.15e9 fits in uint32_t. Add half divisor to round. */
    uint32_t scaled = (17500u * (uint32_t)raw + 32767u) / 65535u;
    return (int16_t)((int32_t)scaled - 4500);
}

uint16_t sht31_raw_to_centi_rh(uint16_t raw)
{
    return (uint16_t)((10000u * (uint32_t)raw + 32767u) / 65535u);
}

int sht31_measure(sht31_t *dev, sht31_sample_t *out)
{
    uint8_t rx[6];

    if (dev == NULL || out == NULL) {
        return ERR_ARG;
    }
    int rc = send_cmd(dev, CMD_MEAS_HIGH_NOSTRETCH);
    if (rc != ERR_OK) {
        return rc;
    }
    dev->time->sleep_ms(SHT31_MEAS_WAIT_MS);

    rc = dev->bus->read(dev->bus->ctx, dev->addr, rx, sizeof(rx));
    if (rc != ERR_OK) {
        return rc;
    }
    /* Each 16-bit word is followed by its own CRC-8. */
    if (crc8_sht31(&rx[0], 2) != rx[2] || crc8_sht31(&rx[3], 2) != rx[5]) {
        return ERR_CRC;
    }
    out->temp_centi_c = sht31_raw_to_centi_c((uint16_t)((rx[0] << 8) | rx[1]));
    out->rh_centi_pct = sht31_raw_to_centi_rh((uint16_t)((rx[3] << 8) | rx[4]));
    return ERR_OK;
}

int sht31_soft_reset(sht31_t *dev)
{
    if (dev == NULL) {
        return ERR_ARG;
    }
    int rc = send_cmd(dev, CMD_SOFT_RESET);
    if (rc == ERR_OK) {
        dev->time->sleep_ms(2);   /* datasheet: soft reset time 1.5 ms max */
    }
    return rc;
}
