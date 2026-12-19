#include "ram_flash.h"
#include "common.h"
#include <string.h>

/* Consume one byte of the power budget. @return false when power just died. */
static bool spend(ram_flash_t *rf)
{
    if (rf->cut_budget < 0) {
        return true;
    }
    if (rf->cut_budget == 0) {
        rf->powered = false;
        return false;
    }
    rf->cut_budget--;
    return true;
}

static int rf_read(void *ctx, uint32_t addr, void *buf, size_t len)
{
    ram_flash_t *rf = ctx;
    if (!rf->powered || addr + len > rf->size) {
        return ERR_FLASH;
    }
    memcpy(buf, &rf->mem[addr], len);
    return ERR_OK;
}

static int rf_program(void *ctx, uint32_t addr, const void *data, size_t len)
{
    ram_flash_t *rf = ctx;
    const uint8_t *d = data;
    if (!rf->powered || addr + len > rf->size ||
        (addr % FLASH_PAGE_SIZE) + len > FLASH_PAGE_SIZE) {
        return ERR_FLASH;
    }
    rf->programs++;
    for (size_t i = 0; i < len; i++) {
        if (!spend(rf)) {
            return ERR_FLASH;                 /* torn write */
        }
        rf->mem[addr + i] &= d[i];            /* NOR: 1 -> 0 only */
    }
    return ERR_OK;
}

static int rf_erase(void *ctx, uint32_t addr)
{
    ram_flash_t *rf = ctx;
    uint32_t base = addr & ~(FLASH_SECTOR_SIZE - 1u);
    if (!rf->powered || base + FLASH_SECTOR_SIZE > rf->size) {
        return ERR_FLASH;
    }
    rf->erases++;
    for (uint32_t i = 0; i < FLASH_SECTOR_SIZE; i++) {
        if (!spend(rf)) {
            return ERR_FLASH;                 /* interrupted erase */
        }
        rf->mem[base + i] = 0xFF;
    }
    return ERR_OK;
}

void ram_flash_init(ram_flash_t *rf, uint8_t *mem, uint32_t size)
{
    memset(rf, 0, sizeof(*rf));
    memset(mem, 0xFF, size);
    rf->mem = mem;
    rf->size = size;
    rf->cut_budget = -1;
    rf->powered = true;
    rf->fi.read = rf_read;
    rf->fi.program = rf_program;
    rf->fi.erase_sector = rf_erase;
    rf->fi.ctx = rf;
}

void ram_flash_cut_after(ram_flash_t *rf, long bytes)
{
    rf->cut_budget = bytes;
}

void ram_flash_power_on(ram_flash_t *rf)
{
    rf->powered = true;
    rf->cut_budget = -1;
}
