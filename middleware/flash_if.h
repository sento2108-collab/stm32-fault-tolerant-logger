/**
 * @file flash_if.h
 * @brief Minimal NOR-flash interface consumed by log_store.
 *
 * Decouples the log logic from the W25Q32 driver so it can be unit-tested on
 * the host against a RAM model that injects power loss.
 *
 * NOR semantics the log relies on:
 *   - erase sets a whole sector to 0xFF;
 *   - program can only clear bits (1 -> 0) and must stay inside one page.
 */
#ifndef FLASH_IF_H
#define FLASH_IF_H

#include <stdint.h>
#include <stddef.h>

#define FLASH_PAGE_SIZE    256u
#define FLASH_SECTOR_SIZE  4096u

typedef struct {
    int (*read)(void *ctx, uint32_t addr, void *buf, size_t len);
    int (*program)(void *ctx, uint32_t addr, const void *data, size_t len);
    int (*erase_sector)(void *ctx, uint32_t addr);
    void *ctx;
} flash_if_t;

#endif /* FLASH_IF_H */
