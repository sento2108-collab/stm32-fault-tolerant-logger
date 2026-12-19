/**
 * @file protocol.h
 * @brief Binary command protocol over UART (shared with tools/logger_proto.py).
 *
 * Frame layout (bytes):
 *
 *   +------+-----+-----+-----+-----------------+--------+--------+
 *   | SOF  | LEN | SEQ | CMD | PAYLOAD[LEN]    | CRC_HI | CRC_LO |
 *   | 0xA5 |0..64|     |     |                 |        |        |
 *   +------+-----+-----+-----+-----------------+--------+--------+
 *
 *   CRC = CRC-16/CCITT-FALSE over LEN, SEQ, CMD and PAYLOAD (big-endian on wire).
 *   Multi-byte payload fields are little-endian.
 *
 * Responses echo SEQ and use CMD | 0x80. The first payload byte of every
 * response is a status code (proto_status_t). A frame with a bad CRC is
 * answered with CMD = PROTO_CMD_NACK, status PROTO_ST_ERR_CRC.
 *
 * Why binary + CRC instead of a text CLI: fixed-size parsing with no sscanf
 * (smaller flash, no heap), deterministic worst-case parse time in the task,
 * and corruption detection. The human-friendly CLI lives on the PC side.
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define PROTO_SOF          0xA5u
#define PROTO_MAX_PAYLOAD  64u
#define PROTO_OVERHEAD     6u    /* SOF + LEN + SEQ + CMD + CRC16 */
#define PROTO_MAX_FRAME    (PROTO_MAX_PAYLOAD + PROTO_OVERHEAD)
#define PROTO_RESP_FLAG    0x80u

/* Commands (host -> node). */
typedef enum {
    PROTO_CMD_PING           = 0x00,
    PROTO_CMD_GET_STATUS     = 0x01,
    PROTO_CMD_SET_INTERVAL   = 0x02, /* u16 seconds, 1..3600              */
    PROTO_CMD_DUMP_LOG       = 0x03, /* u16 n: newest n records           */
    PROTO_CMD_CLEAR_LOG      = 0x04,
    PROTO_CMD_FORCE_WDG_TEST = 0x05, /* SensorTask deadlocks -> IWDG reset */
    PROTO_CMD_GET_FAULT_INFO = 0x06,
    PROTO_CMD_SET_TIME       = 0x07, /* u32 Unix time                     */
    PROTO_CMD_FORCE_FAULT    = 0x08, /* trigger a HardFault (test only)   */
    PROTO_CMD_CLEAR_FAULT    = 0x09,
    PROTO_CMD_NACK           = 0x7F, /* node -> host only                 */
} proto_cmd_t;

typedef enum {
    PROTO_ST_OK          = 0x00,
    PROTO_ST_DATA        = 0x01, /* one record of a DUMP_LOG stream        */
    PROTO_ST_ERR_CRC     = 0x10,
    PROTO_ST_ERR_LEN     = 0x11,
    PROTO_ST_ERR_UNKNOWN = 0x12,
    PROTO_ST_ERR_ARG     = 0x13,
    PROTO_ST_ERR_BUSY    = 0x14,
    PROTO_ST_ERR_STORAGE = 0x15,
} proto_status_t;

typedef struct {
    uint8_t cmd;
    uint8_t seq;
    uint8_t len;
    uint8_t payload[PROTO_MAX_PAYLOAD];
} proto_frame_t;

typedef enum {
    PROTO_PARSE_NONE = 0,  /* need more bytes                         */
    PROTO_PARSE_FRAME,     /* complete, CRC-valid frame in *out        */
    PROTO_PARSE_ERR_CRC,   /* frame dropped: CRC mismatch              */
    PROTO_PARSE_ERR_LEN,   /* frame dropped: LEN > PROTO_MAX_PAYLOAD   */
} proto_parse_result_t;

typedef struct {
    uint8_t state;
    uint8_t idx;
    uint16_t crc_rx;
    proto_frame_t frame;
} proto_parser_t;

/**
 * Serialise @p f into @p out.
 * @return frame length in bytes, or 0 if @p out_size is too small / LEN invalid.
 */
size_t proto_encode(const proto_frame_t *f, uint8_t *out, size_t out_size);

void proto_parser_reset(proto_parser_t *p);

/** true while the parser holds a partial frame (used for inter-byte timeout). */
bool proto_parser_busy(const proto_parser_t *p);

/**
 * Feed one byte. Bytes before a SOF are ignored, so the parser resynchronises
 * on the next SOF after noise or a dropped frame.
 */
proto_parse_result_t proto_parser_feed(proto_parser_t *p, uint8_t byte, proto_frame_t *out);

#endif /* PROTOCOL_H */
