/**
 * @file crc.c
 *
 * Design note: CRC-16 uses a 16-entry nibble table (32 bytes of .rodata)
 * instead of the classic 256-entry table (512 bytes). It is ~2x slower than
 * the byte table but ~4x faster than bit-by-bit, which is the right trade-off
 * for a 64 KB part where frames and records are at most ~70 bytes long.
 */
#include "crc.h"

static const uint16_t s_crc16_nibble[16] = {
    0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
    0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF,
};

uint16_t crc16_ccitt(uint16_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    while (len--) {
        uint8_t b = *p++;
        crc = (uint16_t)((crc << 4) ^ s_crc16_nibble[(crc >> 12) ^ (b >> 4)]);
        crc = (uint16_t)((crc << 4) ^ s_crc16_nibble[(crc >> 12) ^ (b & 0x0Fu)]);
    }
    return crc;
}

uint8_t crc8_sht31(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFFu;

    while (len--) {
        crc ^= *data++;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x31u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}
