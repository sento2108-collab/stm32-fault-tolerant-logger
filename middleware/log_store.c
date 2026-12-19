/**
 * @file log_store.c
 * @brief See log_store.h for the on-flash format and power-fail invariants.
 */
#include "log_store.h"
#include "common.h"
#include "crc.h"
#include <string.h>

#define REC_OFF_MAGIC    0u
#define REC_OFF_SEQ      2u
#define REC_OFF_PAYLOAD  6u
#define REC_OFF_CRC      14u
#define MAX_WRITE_TRIES  3u
#define BLANK_CHUNK      64u

/* Wrap-safe "a is newer than b" for 32-bit sequence numbers. */
static bool seq_newer(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) > 0;
}

static uint32_t slot_addr(const log_store_t *ls, uint16_t sector, uint16_t slot)
{
    return ls->base + (uint32_t)sector * FLASH_SECTOR_SIZE + (uint32_t)slot * LOG_RECORD_SIZE;
}

static bool is_blank(const uint8_t *p, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (p[i] != 0xFFu) {
            return false;
        }
    }
    return true;
}

static int read_slot(const log_store_t *ls, uint16_t sector, uint16_t slot, uint8_t rec[LOG_RECORD_SIZE])
{
    return ls->flash->read(ls->flash->ctx, slot_addr(ls, sector, slot), rec, LOG_RECORD_SIZE);
}

static bool decode(const log_store_t *ls, const uint8_t rec[LOG_RECORD_SIZE], uint32_t *seq,
                   uint8_t *payload)
{
    if (get_u16le(&rec[REC_OFF_MAGIC]) != ls->magic) {
        return false;
    }
    if (crc16_ccitt(CRC16_INIT, rec, REC_OFF_CRC) != get_u16le(&rec[REC_OFF_CRC])) {
        return false;
    }
    if (seq != NULL) {
        *seq = get_u32le(&rec[REC_OFF_SEQ]);
    }
    if (payload != NULL) {
        memcpy(payload, &rec[REC_OFF_PAYLOAD], LOG_PAYLOAD_SIZE);
    }
    return true;
}

static void encode(const log_store_t *ls, uint32_t seq, const uint8_t *payload, uint8_t rec[LOG_RECORD_SIZE])
{
    put_u16le(&rec[REC_OFF_MAGIC], ls->magic);
    put_u32le(&rec[REC_OFF_SEQ], seq);
    memcpy(&rec[REC_OFF_PAYLOAD], payload, LOG_PAYLOAD_SIZE);
    put_u16le(&rec[REC_OFF_CRC], crc16_ccitt(CRC16_INIT, rec, REC_OFF_CRC));
}

/* First valid record of a sector. Scans until a blank slot (records are
 * written sequentially, so nothing follows a blank slot).
 * @return 1 found, 0 none, <0 flash error. */
static int sector_first_seq(log_store_t *ls, uint16_t sector, uint32_t *seq)
{
    uint8_t rec[LOG_RECORD_SIZE];

    for (uint16_t slot = 0; slot < LOG_SLOTS_PER_SECTOR; slot++) {
        int rc = read_slot(ls, sector, slot, rec);
        if (rc != ERR_OK) {
            return rc;
        }
        if (is_blank(rec, sizeof(rec))) {
            return 0;
        }
        if (decode(ls, rec, seq, NULL)) {
            return 1;
        }
    }
    return 0;
}

/* Oldest stored record: first valid sector walking forward from the head. */
static int find_oldest(log_store_t *ls, uint16_t from_sector)
{
    for (uint16_t k = 1; k <= ls->sector_count; k++) {
        uint16_t s = (uint16_t)((from_sector + k) % ls->sector_count);
        uint32_t seq;
        int rc = sector_first_seq(ls, s, &seq);
        if (rc < 0) {
            return rc;
        }
        if (rc == 1) {
            ls->oldest_seq = seq;
            return ERR_OK;
        }
    }
    ls->oldest_seq = ls->next_seq; /* empty */
    return ERR_OK;
}

int log_store_init(log_store_t *ls, const flash_if_t *flash, uint32_t base,
                   uint16_t sector_count, uint16_t magic)
{
    if (ls == NULL || flash == NULL || flash->read == NULL || flash->program == NULL ||
        flash->erase_sector == NULL || sector_count < 2u || (base % FLASH_SECTOR_SIZE) != 0u ||
        magic == 0xFFFFu) {
        return ERR_ARG;
    }
    memset(ls, 0, sizeof(*ls));
    ls->flash = flash;
    ls->base = base;
    ls->sector_count = sector_count;
    ls->magic = magic;
    return ERR_OK;
}

int log_store_mount(log_store_t *ls)
{
    if (ls == NULL || ls->flash == NULL) {
        return ERR_ARG;
    }
    ls->mounted = false;
    ls->stats.mounts++;

    /* 1. The sector whose first record has the highest seq holds the head. */
    bool found = false;
    uint32_t best_seq = 0;
    uint16_t best_sector = 0;

    for (uint16_t s = 0; s < ls->sector_count; s++) {
        uint32_t seq;
        int rc = sector_first_seq(ls, s, &seq);
        if (rc < 0) {
            return rc;
        }
        if (rc == 1 && (!found || seq_newer(seq, best_seq))) {
            found = true;
            best_seq = seq;
            best_sector = s;
        }
    }

    if (!found) {
        ls->head_sector = 0;
        ls->head_slot = 0;
        ls->next_seq = 1;
        ls->oldest_seq = 1;
        ls->mounted = true;
        return ERR_OK;
    }

    /* 2. Inside that sector: head = after the last non-blank slot. */
    uint8_t rec[LOG_RECORD_SIZE];
    int last_used = -1;
    uint32_t max_seq = best_seq;

    for (uint16_t slot = 0; slot < LOG_SLOTS_PER_SECTOR; slot++) {
        int rc = read_slot(ls, best_sector, slot, rec);
        if (rc != ERR_OK) {
            return rc;
        }
        if (is_blank(rec, sizeof(rec))) {
            break;
        }
        last_used = slot;
        uint32_t seq;
        if (decode(ls, rec, &seq, NULL)) {
            if (seq_newer(seq, max_seq)) {
                max_seq = seq;
            }
        } else {
            ls->stats.corrupt_skipped++;   /* torn write: leave it, skip it */
        }
    }

    ls->next_seq = max_seq + 1u;
    ls->head_sector = best_sector;
    ls->head_slot = (uint16_t)(last_used + 1);
    if (ls->head_slot >= LOG_SLOTS_PER_SECTOR) {
        ls->head_slot = 0;
        ls->head_sector = (uint16_t)((best_sector + 1u) % ls->sector_count);
    }

    int rc = find_oldest(ls, best_sector);
    if (rc != ERR_OK) {
        return rc;
    }
    ls->mounted = true;
    return ERR_OK;
}

/* Make sure the head sector is fully erased before the first write into it. */
static int prepare_sector(log_store_t *ls, uint16_t sector)
{
    uint8_t chunk[BLANK_CHUNK];
    uint32_t addr = ls->base + (uint32_t)sector * FLASH_SECTOR_SIZE;
    bool blank = true;

    for (uint32_t off = 0; off < FLASH_SECTOR_SIZE && blank; off += BLANK_CHUNK) {
        int rc = ls->flash->read(ls->flash->ctx, addr + off, chunk, sizeof(chunk));
        if (rc != ERR_OK) {
            return rc;
        }
        blank = is_blank(chunk, sizeof(chunk));
    }
    if (blank) {
        return ERR_OK;
    }

    int rc = ls->flash->erase_sector(ls->flash->ctx, addr);
    ls->stats.sector_erases++;
    if (rc != ERR_OK) {
        ls->stats.write_errors++;
        return rc;
    }
    /* The erased sector may have held the oldest data. */
    return find_oldest(ls, sector);
}

static void advance_head(log_store_t *ls)
{
    if (++ls->head_slot >= LOG_SLOTS_PER_SECTOR) {
        ls->head_slot = 0;
        ls->head_sector = (uint16_t)((ls->head_sector + 1u) % ls->sector_count);
    }
}

int log_store_append(log_store_t *ls, const uint8_t payload[LOG_PAYLOAD_SIZE], uint32_t *seq_out)
{
    if (ls == NULL || payload == NULL) {
        return ERR_ARG;
    }
    if (!ls->mounted) {
        return ERR_STATE;
    }

    uint8_t rec[LOG_RECORD_SIZE];
    uint8_t check[LOG_RECORD_SIZE];
    unsigned failures = 0;

    for (uint32_t guard = 0; guard <= LOG_SLOTS_PER_SECTOR; guard++) {
        int rc;
        if (ls->head_slot == 0u) {
            rc = prepare_sector(ls, ls->head_sector);
            if (rc != ERR_OK) {
                return rc;
            }
        }

        rc = read_slot(ls, ls->head_sector, ls->head_slot, check);
        if (rc != ERR_OK) {
            return rc;
        }
        if (!is_blank(check, sizeof(check))) {
            ls->stats.corrupt_skipped++;   /* never program over used bits */
            advance_head(ls);
            continue;
        }

        uint32_t addr = slot_addr(ls, ls->head_sector, ls->head_slot);
        encode(ls, ls->next_seq, payload, rec);
        rc = ls->flash->program(ls->flash->ctx, addr, rec, sizeof(rec));
        if (rc == ERR_OK) {
            rc = ls->flash->read(ls->flash->ctx, addr, check, sizeof(check));
        }
        if (rc != ERR_OK || memcmp(rec, check, sizeof(rec)) != 0) {
            ls->stats.write_errors++;
            advance_head(ls);              /* burn the slot, try the next */
            if (++failures >= MAX_WRITE_TRIES) {
                return ERR_FLASH;
            }
            continue;
        }

        if (seq_out != NULL) {
            *seq_out = ls->next_seq;
        }
        ls->next_seq++;
        advance_head(ls);
        return ERR_OK;
    }
    return ERR_FLASH;
}

void log_store_set_floor(log_store_t *ls, uint32_t floor)
{
    ls->floor_seq = floor;
}

uint32_t log_store_count(const log_store_t *ls)
{
    uint32_t start = ls->oldest_seq;
    if (seq_newer(ls->floor_seq, start)) {
        start = ls->floor_seq;
    }
    if (!seq_newer(ls->next_seq, start)) {
        return 0;
    }
    return ls->next_seq - start;
}

void log_store_iter_newest(const log_store_t *ls, log_iter_t *it)
{
    it->sector = ls->head_sector;
    it->slot = ls->head_slot;
    it->visited = 0;
    it->last_seq = ls->next_seq;
}

int log_store_iter_prev(log_store_t *ls, log_iter_t *it, uint32_t *seq, uint8_t payload[LOG_PAYLOAD_SIZE])
{
    const uint32_t total = (uint32_t)ls->sector_count * LOG_SLOTS_PER_SECTOR;
    uint8_t rec[LOG_RECORD_SIZE];

    if (!ls->mounted) {
        return ERR_STATE;
    }
    while (it->visited < total) {
        if (it->slot == 0u) {
            it->sector = (uint16_t)((it->sector + ls->sector_count - 1u) % ls->sector_count);
            it->slot = LOG_SLOTS_PER_SECTOR;
        }
        it->slot--;
        it->visited++;

        int rc = read_slot(ls, it->sector, it->slot, rec);
        if (rc != ERR_OK) {
            return rc;
        }
        if (is_blank(rec, sizeof(rec))) {
            return 0;                      /* reached erased space: end */
        }
        uint32_t s;
        if (!decode(ls, rec, &s, payload)) {
            continue;                      /* torn record: skip */
        }
        /* Stale leftovers (e.g. from an interrupted erase) break ordering. */
        if (!seq_newer(it->last_seq, s) || seq_newer(ls->floor_seq, s)) {
            return 0;
        }
        it->last_seq = s;
        if (seq != NULL) {
            *seq = s;
        }
        return 1;
    }
    return 0;
}

int log_store_latest(log_store_t *ls, uint32_t *seq, uint8_t payload[LOG_PAYLOAD_SIZE])
{
    log_iter_t it;
    log_store_iter_newest(ls, &it);
    int rc = log_store_iter_prev(ls, &it, seq, payload);
    if (rc < 0) {
        return rc;
    }
    return (rc == 1) ? ERR_OK : ERR_EMPTY;
}
