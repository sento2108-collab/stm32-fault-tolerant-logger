/**
 * @file sht31.h
 * @brief Sensirion SHT31 temperature / humidity sensor driver.
 *
 * Reference: Sensirion "Datasheet SHT3x-DIS" (cross-check against your revision,
 * table numbers differ between revisions):
 *   - "Measurement Commands for Single Shot Data Acquisition Mode"
 *     (0x2400: high repeatability, clock stretching disabled)
 *   - "System Timing Specifications": tMEAS high repeatability 15.5 ms max
 *   - "Checksum Calculation": CRC-8, poly 0x31, init 0xFF, CRC(0xBEEF) = 0x92
 *   - "Conversion of Signal Output": T = -45 + 175*S/(2^16-1), RH = 100*S/(2^16-1)
 *
 * Why "no clock stretching": the STM32F103x8/xB errata sheet (ES0340, I2C
 * section) lists several I2C limitations that make clock
 * stretching fragile, and polling with a fixed wait keeps the bus free.
 */
#ifndef SHT31_H
#define SHT31_H

#include <stdint.h>
#include "bus.h"

#define SHT31_ADDR_DEFAULT  0x44u   /* ADDR pin low  */
#define SHT31_ADDR_ALT      0x45u   /* ADDR pin high */
#define SHT31_MEAS_WAIT_MS  16u     /* > 15.5 ms max */

typedef struct {
    int16_t temp_centi_c;    /* 0.01 degC */
    uint16_t rh_centi_pct;   /* 0.01 %RH  */
} sht31_sample_t;

typedef struct {
    const i2c_bus_t *bus;
    const time_if_t *time;
    uint8_t addr;
} sht31_t;

int sht31_init(sht31_t *dev, const i2c_bus_t *bus, const time_if_t *time, uint8_t addr);

/** Single-shot, high-repeatability measurement (blocks ~16 ms via sleep_ms). */
int sht31_measure(sht31_t *dev, sht31_sample_t *out);

int sht31_soft_reset(sht31_t *dev);

/** Fixed-point conversion (no FPU on Cortex-M3), exposed for unit tests. */
int16_t sht31_raw_to_centi_c(uint16_t raw);
uint16_t sht31_raw_to_centi_rh(uint16_t raw);

#endif /* SHT31_H */
