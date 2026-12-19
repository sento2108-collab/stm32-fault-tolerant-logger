/**
 * @file crc.h
 * @brief CRC-16/CCITT-FALSE (frames, flash records) and CRC-8 (SHT31).
 */
#ifndef CRC_H
#define CRC_H

#include <stdint.h>
#include <stddef.h>

#define CRC16_INIT 0xFFFFu

/**
 * CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, xorout 0.
 * Check value: crc16_ccitt("123456789") == 0x29B1.
 * Pass the previous result as @p crc to process data in chunks.
 */
uint16_t crc16_ccitt(uint16_t crc, const void *data, size_t len);

/**
 * Sensirion CRC-8: poly 0x31, init 0xFF, no reflection, xorout 0
 * (SHT3x datasheet, section 4.12). Check value: crc8_sht31({0xBE,0xEF}) == 0x92.
 */
uint8_t crc8_sht31(const uint8_t *data, size_t len);

#endif /* CRC_H */
