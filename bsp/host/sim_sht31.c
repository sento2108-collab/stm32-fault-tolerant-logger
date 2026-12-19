/**
 * @file sim_sht31.c
 * @brief Behavioural model of an SHT31 on the I2C bus.
 *
 * - single-shot command 0x2400 starts a conversion; reading before 15 ms
 *   have elapsed is NACKed (real behaviour with clock stretching disabled)
 * - values follow a slow daily-like sine plus noise
 * - fault injection: SDA held low (bus stuck until N SCL clocks), CRC errors,
 *   missing sensor
 */
#include "sim.h"
#include "common.h"
#include "crc.h"
#include <math.h>
#include <stdlib.h>

#define SHT31_ADDR 0x44u
#define MEAS_TIME_MS 15u

static sim_shared_t *S;
static uint32_t s_meas_start;
static bool s_measuring;
static bool s_scl = true;
static int s_clocks_seen;

void sim_sht31_init(sim_shared_t *shared)
{
    S = shared;
    s_measuring = false;
    s_clocks_seen = 0;
    srand((unsigned)sim_millis() ^ 0x5EED);
}

static bool bus_stuck(void)
{
    return S->sda_stuck_clocks > 0;
}

int sim_sht31_i2c_write(uint8_t addr, const uint8_t *data, unsigned len)
{
    if (bus_stuck()) {
        return ERR_BUS;          /* STM32 would report BUSY: SDA low before START */
    }
    if (addr != SHT31_ADDR || S->sht_absent) {
        return ERR_NACK;
    }
    if (len == 2 && data[0] == 0x24 && data[1] == 0x00) {
        s_measuring = true;
        s_meas_start = sim_millis();
    } else if (len == 2 && data[0] == 0x30 && data[1] == 0xA2) {
        s_measuring = false;     /* soft reset */
    }
    return ERR_OK;
}

static uint16_t to_raw_t(double t)
{
    double raw = (t + 45.0) * 65535.0 / 175.0;
    return (uint16_t)(raw < 0 ? 0 : raw > 65535 ? 65535 : raw);
}

static uint16_t to_raw_rh(double rh)
{
    double raw = rh * 65535.0 / 100.0;
    return (uint16_t)(raw < 0 ? 0 : raw > 65535 ? 65535 : raw);
}

int sim_sht31_i2c_read(uint8_t addr, uint8_t *data, unsigned len)
{
    if (bus_stuck()) {
        return ERR_BUS;
    }
    if (addr != SHT31_ADDR || S->sht_absent) {
        return ERR_NACK;
    }
    if (!s_measuring || (sim_millis() - s_meas_start) < MEAS_TIME_MS) {
        return ERR_NACK;         /* no data ready */
    }
    s_measuring = false;

    double t_s = sim_millis() / 1000.0;
    double noise = ((rand() % 21) - 10) / 200.0;     /* +-0.05 */
    double temp = 27.0 + 3.0 * sin(2.0 * M_PI * t_s / 240.0) + noise;
    double rh = 62.0 - 9.0 * sin(2.0 * M_PI * t_s / 240.0) + 2.0 * noise;

    uint8_t frame[6];
    uint16_t rt = to_raw_t(temp), rr = to_raw_rh(rh);
    frame[0] = (uint8_t)(rt >> 8);
    frame[1] = (uint8_t)rt;
    frame[2] = crc8_sht31(&frame[0], 2);
    frame[3] = (uint8_t)(rr >> 8);
    frame[4] = (uint8_t)rr;
    frame[5] = crc8_sht31(&frame[3], 2);
    if (S->sht_crc_errors > 0) {
        S->sht_crc_errors--;
        frame[2] ^= 0x5A;        /* line noise flips CRC bits */
    }
    for (unsigned i = 0; i < len && i < sizeof(frame); i++) {
        data[i] = frame[i];
    }
    return ERR_OK;
}

/* Bus-clear support: the "slave" releases SDA after enough falling SCL edges. */
void sim_sht31_scl(bool high)
{
    if (s_scl && !high && bus_stuck()) {
        s_clocks_seen++;
        if (S->sda_stuck_clocks != 99 && s_clocks_seen >= S->sda_stuck_clocks) {
            S->sda_stuck_clocks = 0;
            s_clocks_seen = 0;
            s_measuring = false;
        }
    }
    s_scl = high;
}

bool sim_sht31_sda(void)
{
    return !bus_stuck();
}
