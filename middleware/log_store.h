/**
 * @file log_store.h
 * @brief Power-fail-safe circular log of fixed 16-byte records on NOR flash.
 *
 * Record layout (16 bytes, little-endian, 256 records per 4 KB sector):
 *
 *   offset 0  u16 magic      identifies the log instance (data / config)
 *   offset 2  u32 seq        monotonically increasing sequence number
 *   offset 6  u8  payload[8] application data
 *   offset 14 u16 crc        CRC-16/CCITT over bytes 0..13
 *
 * Invariants that make it survive a power cut at any instant:
 *   1. Records are only ever appended into erased (0xFF) slots.
 *   2. A slot is valid only if magic and CRC match; a torn write fails the CRC
 *      and is skipped on the next mount (never overwritten in place).
 *   3. Entering a sector always starts with a blank check; a sector that is
 *      not fully erased (e.g. erase interrupted by power loss) is re-erased.
 *   4. The newest record is the one with the highest seq, so no separate
 *      "head pointer" has to be persisted (it would wear one sector and could
 *      itself be torn).
 *
 * Wear levelling falls out of the ring: every sector is erased exactly once
 * per lap of the log.
 */
#ifndef LOG_STORE_H
#define LOG_STORE_H

#include <stdint.h>
#include <stdbool.h>
#include "flash_if.h"

#define LOG_RECORD_SIZE      16u
#define LOG_PAYLOAD_SIZE     8u
#define LOG_SLOTS_PER_SECTOR (FLASH_SECTOR_SIZE / LOG_RECORD_SIZE)

typedef struct {
    uint32_t mounts;
    uint32_t sector_erases;
    uint32_t corrupt_skipped;  /* torn / corrupted slots seen          */
    uint32_t write_errors;     /* program or verify failures           */
} log_stats_t;

typedef struct {
    /* configuration (set by log_store_init) */
    const flash_if_t *flash;
    uint32_t base;             /* byte address of first sector         */
    uint16_t sector_count;     /* >= 2                                 */
    uint16_t magic;

    /* runtime state */
    bool mounted;
    uint16_t head_sector;      /* where the next record goes           */
    uint16_t head_slot;
    uint32_t next_seq;
    uint32_t oldest_seq;       /* first record still stored            */
    uint32_t floor_seq;        /* records with seq < floor are hidden  */
    log_stats_t stats;
} log_store_t;

typedef struct {
    uint16_t sector;
    uint16_t slot;             /* one past the slot to read next       */
    uint32_t visited;
    uint32_t last_seq;         /* seq of the record returned last      */
} log_iter_t;

int log_store_init(log_store_t *ls, const flash_if_t *flash, uint32_t base,
                   uint16_t sector_count, uint16_t magic);

/** Scan flash and rebuild head / next_seq. Must be called before use. */
int log_store_mount(log_store_t *ls);

/** Append one record. @p seq_out (optional) receives its sequence number. */
int log_store_append(log_store_t *ls, const uint8_t payload[LOG_PAYLOAD_SIZE],
                     uint32_t *seq_out);

/** Hide every record with seq < @p floor (logical clear, no erase needed). */
void log_store_set_floor(log_store_t *ls, uint32_t floor);

/** Number of visible records (upper bound if corrupt slots were skipped). */
uint32_t log_store_count(const log_store_t *ls);

/** Start iterating from the newest record towards older ones. */
void log_store_iter_newest(const log_store_t *ls, log_iter_t *it);

/**
 * Fetch the next older valid record.
 * @return 1 record returned, 0 no more records, <0 flash error.
 */
int log_store_iter_prev(log_store_t *ls, log_iter_t *it, uint32_t *seq,
                        uint8_t payload[LOG_PAYLOAD_SIZE]);

/** Convenience: newest visible record. @return ERR_OK or ERR_EMPTY. */
int log_store_latest(log_store_t *ls, uint32_t *seq, uint8_t payload[LOG_PAYLOAD_SIZE]);

#endif /* LOG_STORE_H */
