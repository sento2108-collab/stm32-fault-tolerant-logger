/**
 * @file w25q.c
 */
#include "w25q.h"
#include "common.h"

#define CMD_WRITE_ENABLE   0x06u
#define CMD_READ_SR1       0x05u
#define CMD_READ_DATA      0x03u
#define CMD_PAGE_PROGRAM   0x02u
#define CMD_SECTOR_ERASE   0x20u
#define CMD_JEDEC_ID       0x9Fu
#define CMD_POWER_DOWN     0xB9u
#define CMD_RELEASE_PD     0xABu

#define SR1_BUSY 0x01u
#define SR1_WEL  0x02u

static int cmd_only(w25q_t *dev, uint8_t cmd)
{
    dev->spi->select(dev->spi->ctx, true);
    int rc = dev->spi->transfer(dev->spi->ctx, &cmd, NULL, 1);
    dev->spi->select(dev->spi->ctx, false);
    return rc;
}

static int cmd_addr(w25q_t *dev, uint8_t cmd, uint32_t addr)
{
    uint8_t hdr[4] = { cmd, (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr };
    return dev->spi->transfer(dev->spi->ctx, hdr, NULL, sizeof(hdr));
}

static int read_sr1(w25q_t *dev, uint8_t *sr)
{
    uint8_t tx[2] = { CMD_READ_SR1, 0xFF };
    uint8_t rx[2] = { 0 };
    dev->spi->select(dev->spi->ctx, true);
    int rc = dev->spi->transfer(dev->spi->ctx, tx, rx, sizeof(tx));
    dev->spi->select(dev->spi->ctx, false);
    *sr = rx[1];
    return rc;
}

/* Poll BUSY. Sleeps 1 ms between polls so a 45 ms sector erase does not burn
 * the CPU (other tasks run while the flash works). */
static int wait_ready(w25q_t *dev, uint32_t timeout_ms)
{
    uint32_t start = dev->time->millis();
    for (;;) {
        uint8_t sr;
        int rc = read_sr1(dev, &sr);
        if (rc != ERR_OK) {
            return rc;
        }
        if ((sr & SR1_BUSY) == 0u) {
            return ERR_OK;
        }
        if ((uint32_t)(dev->time->millis() - start) > timeout_ms) {
            return ERR_TIMEOUT;
        }
        dev->time->sleep_ms(1);
    }
}

static int write_enable(w25q_t *dev)
{
    int rc = cmd_only(dev, CMD_WRITE_ENABLE);
    if (rc != ERR_OK) {
        return rc;
    }
    uint8_t sr;
    rc = read_sr1(dev, &sr);
    if (rc != ERR_OK) {
        return rc;
    }
    return (sr & SR1_WEL) ? ERR_OK : ERR_FLASH;   /* e.g. write-protect active */
}

/* flash_if_t adapter */
static int fi_read(void *ctx, uint32_t addr, void *buf, size_t len)
{
    return w25q_read((w25q_t *)ctx, addr, buf, len);
}

static int fi_program(void *ctx, uint32_t addr, const void *data, size_t len)
{
    return w25q_program_page((w25q_t *)ctx, addr, data, len);
}

static int fi_erase(void *ctx, uint32_t addr)
{
    return w25q_erase_sector((w25q_t *)ctx, addr);
}

int w25q_init(w25q_t *dev, const spi_dev_t *spi, const time_if_t *time)
{
    if (dev == NULL || spi == NULL || time == NULL) {
        return ERR_ARG;
    }
    dev->spi = spi;
    dev->time = time;
    dev->flash.read = fi_read;
    dev->flash.program = fi_program;
    dev->flash.erase_sector = fi_erase;
    dev->flash.ctx = dev;

    int rc = cmd_only(dev, CMD_RELEASE_PD);
    if (rc != ERR_OK) {
        return rc;
    }
    time->sleep_ms(1);                       /* tRES1 = 3 us max */

    uint8_t tx[4] = { CMD_JEDEC_ID, 0xFF, 0xFF, 0xFF };
    uint8_t rx[4] = { 0 };
    spi->select(spi->ctx, true);
    rc = spi->transfer(spi->ctx, tx, rx, sizeof(tx));
    spi->select(spi->ctx, false);
    if (rc != ERR_OK) {
        return rc;
    }
    dev->jedec[0] = rx[1];
    dev->jedec[1] = rx[2];
    dev->jedec[2] = rx[3];
    if (rx[1] != W25Q_JEDEC_MANUF_WINBOND || rx[2] != W25Q_JEDEC_TYPE_SPI || rx[3] < 0x14u ||
        rx[3] > 0x18u) {
        return ERR_ID;                       /* also catches a floating MISO (0xFF/0x00) */
    }
    dev->capacity = 1u << rx[3];
    return ERR_OK;
}

int w25q_read(w25q_t *dev, uint32_t addr, void *buf, size_t len)
{
    if (dev == NULL || buf == NULL || addr + len > dev->capacity) {
        return ERR_ARG;
    }
    dev->spi->select(dev->spi->ctx, true);
    int rc = cmd_addr(dev, CMD_READ_DATA, addr);
    if (rc == ERR_OK) {
        rc = dev->spi->transfer(dev->spi->ctx, NULL, (uint8_t *)buf, len);
    }
    dev->spi->select(dev->spi->ctx, false);
    return rc;
}

int w25q_program_page(w25q_t *dev, uint32_t addr, const void *data, size_t len)
{
    if (dev == NULL || data == NULL || len == 0u || len > FLASH_PAGE_SIZE ||
        (addr % FLASH_PAGE_SIZE) + len > FLASH_PAGE_SIZE || addr + len > dev->capacity) {
        return ERR_ARG;   /* crossing a page would wrap inside the page */
    }
    int rc = write_enable(dev);
    if (rc != ERR_OK) {
        return rc;
    }
    dev->spi->select(dev->spi->ctx, true);
    rc = cmd_addr(dev, CMD_PAGE_PROGRAM, addr);
    if (rc == ERR_OK) {
        rc = dev->spi->transfer(dev->spi->ctx, (const uint8_t *)data, NULL, len);
    }
    dev->spi->select(dev->spi->ctx, false);   /* CS high starts programming */
    if (rc != ERR_OK) {
        return rc;
    }
    return wait_ready(dev, W25Q_TIMEOUT_PROGRAM_MS);
}

int w25q_erase_sector(w25q_t *dev, uint32_t addr)
{
    if (dev == NULL || addr >= dev->capacity) {
        return ERR_ARG;
    }
    int rc = write_enable(dev);
    if (rc != ERR_OK) {
        return rc;
    }
    dev->spi->select(dev->spi->ctx, true);
    rc = cmd_addr(dev, CMD_SECTOR_ERASE, addr & ~(FLASH_SECTOR_SIZE - 1u));
    dev->spi->select(dev->spi->ctx, false);
    if (rc != ERR_OK) {
        return rc;
    }
    return wait_ready(dev, W25Q_TIMEOUT_ERASE_MS);
}

int w25q_power_down(w25q_t *dev)
{
    return (dev == NULL) ? ERR_ARG : cmd_only(dev, CMD_POWER_DOWN);
}
