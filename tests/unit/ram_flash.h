/**
 * @file ram_flash.h
 * @brief RAM-backed NOR flash model for unit tests, with power-cut injection.
 *
 * NOR rules enforced: program only clears bits and may not cross a page;
 * erase sets a 4 KB sector to 0xFF.
 *
 * Power cut: after `cut_budget` more bytes have been programmed/erased the
 * operation stops half-way and the "power" stays off (every further call
 * fails) until ram_flash_power_on() simulates the next boot.
 */
#ifndef RAM_FLASH_H
#define RAM_FLASH_H

#include <stdint.h>
#include <stdbool.h>
#include "flash_if.h"

typedef struct {
    uint8_t *mem;
    uint32_t size;
    long cut_budget;      /* < 0: disabled */
    bool powered;
    uint32_t programs;
    uint32_t erases;
    flash_if_t fi;
} ram_flash_t;

void ram_flash_init(ram_flash_t *rf, uint8_t *mem, uint32_t size);
void ram_flash_cut_after(ram_flash_t *rf, long bytes);
void ram_flash_power_on(ram_flash_t *rf);

#endif /* RAM_FLASH_H */
