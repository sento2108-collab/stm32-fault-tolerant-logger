/**
 * @file common.h
 * @brief Shared error codes and little-endian (de)serialisation helpers.
 *
 * Every module returns an `int`: 0 on success, a negative ERR_* code on
 * failure. Callers are expected to check it (no silently ignored errors).
 */
#ifndef COMMON_H
#define COMMON_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

enum {
    ERR_OK       = 0,
    ERR_TIMEOUT  = -1,  /* peripheral did not respond in time            */
    ERR_NACK     = -2,  /* I2C slave did not acknowledge                 */
    ERR_CRC      = -3,  /* checksum mismatch (sensor, frame or record)   */
    ERR_BUS      = -4,  /* bus error / arbitration lost / bus stuck      */
    ERR_ARG      = -5,  /* invalid argument                              */
    ERR_FLASH    = -6,  /* flash program/erase/verify failure            */
    ERR_ID       = -7,  /* unexpected device ID                          */
    ERR_EMPTY    = -8,  /* nothing to read                               */
    ERR_STATE    = -9,  /* module not initialised / wrong state          */
};

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* Wire format and flash records are little-endian (native on Cortex-M3).
 * Explicit packing keeps the layout independent of struct padding.       */
static inline void put_u16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static inline void put_u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static inline uint16_t get_u16le(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t get_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

#endif /* COMMON_H */
