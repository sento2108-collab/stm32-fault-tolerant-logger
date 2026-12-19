/**
 * @file w25q.h
 * @brief Winbond W25Q32 (32 Mbit / 4 MB) SPI NOR flash driver.
 *
 * Reference: Winbond "W25Q32JV" datasheet (cross-check section numbers against
 * your revision):
 *   - "Instruction Set Table": 0x9F JEDEC ID (EF 40 16), 0x05 Read SR1, 0x06 WREN,
 *     0x03 Read Data, 0x02 Page Program, 0x20 Sector Erase (4 KB), 0xB9/0xAB
 *   - "AC Electrical Characteristics": tPP 3 ms max, tSE 400 ms max
 *   - "Status Registers": SR1 bit0 = BUSY, bit1 = WEL
 *
 * The driver only uses SPI mode 0, standard (single-I/O) read; 0x03 Read is
 * specified up to 50 MHz, the Blue Pill runs SPI1 at 18 MHz.
 */
#ifndef W25Q_H
#define W25Q_H

#include <stdint.h>
#include <stddef.h>
#include "bus.h"
#include "flash_if.h"

#define W25Q_JEDEC_MANUF_WINBOND 0xEFu
#define W25Q_JEDEC_TYPE_SPI      0x40u
#define W25Q_JEDEC_CAP_32MBIT    0x16u
#define W25Q32_CAPACITY          (4u * 1024u * 1024u)

#define W25Q_TIMEOUT_PROGRAM_MS  5u
#define W25Q_TIMEOUT_ERASE_MS    500u

typedef struct {
    const spi_dev_t *spi;
    const time_if_t *time;
    uint32_t capacity;
    uint8_t jedec[3];
    flash_if_t flash;      /* adapter used by log_store */
} w25q_t;

/** Wake from power-down, read and check the JEDEC ID. */
int w25q_init(w25q_t *dev, const spi_dev_t *spi, const time_if_t *time);

int w25q_read(w25q_t *dev, uint32_t addr, void *buf, size_t len);

/** Program up to one page; must not cross a 256-byte page boundary. */
int w25q_program_page(w25q_t *dev, uint32_t addr, const void *data, size_t len);

/** Erase the 4 KB sector containing @p addr. */
int w25q_erase_sector(w25q_t *dev, uint32_t addr);

/** Deep power-down (~1 uA) between bursts of activity. */
int w25q_power_down(w25q_t *dev);

#endif /* W25Q_H */
