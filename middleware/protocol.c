/**
 * @file protocol.c
 */
#include "protocol.h"
#include "crc.h"
#include <string.h>

enum {
    ST_SOF = 0,
    ST_LEN,
    ST_SEQ,
    ST_CMD,
    ST_PAYLOAD,
    ST_CRC_HI,
    ST_CRC_LO,
};

size_t proto_encode(const proto_frame_t *f, uint8_t *out, size_t out_size)
{
    if (f == NULL || out == NULL || f->len > PROTO_MAX_PAYLOAD ||
        out_size < (size_t)f->len + PROTO_OVERHEAD) {
        return 0;
    }
    out[0] = PROTO_SOF;
    out[1] = f->len;
    out[2] = f->seq;
    out[3] = f->cmd;
    memcpy(&out[4], f->payload, f->len);

    uint16_t crc = crc16_ccitt(CRC16_INIT, &out[1], (size_t)f->len + 3u);
    out[4u + f->len] = (uint8_t)(crc >> 8);
    out[5u + f->len] = (uint8_t)crc;
    return (size_t)f->len + PROTO_OVERHEAD;
}

void proto_parser_reset(proto_parser_t *p)
{
    p->state = ST_SOF;
    p->idx = 0;
    p->crc_rx = 0;
}

bool proto_parser_busy(const proto_parser_t *p)
{
    return p->state != ST_SOF;
}

static uint16_t frame_crc(const proto_frame_t *f)
{
    uint8_t hdr[3] = { f->len, f->seq, f->cmd };
    uint16_t crc = crc16_ccitt(CRC16_INIT, hdr, sizeof(hdr));
    return crc16_ccitt(crc, f->payload, f->len);
}

proto_parse_result_t proto_parser_feed(proto_parser_t *p, uint8_t byte, proto_frame_t *out)
{
    switch (p->state) {
    case ST_SOF:
        if (byte == PROTO_SOF) {
            p->state = ST_LEN;
        }
        break;

    case ST_LEN:
        if (byte > PROTO_MAX_PAYLOAD) {
            proto_parser_reset(p);
            return PROTO_PARSE_ERR_LEN;
        }
        p->frame.len = byte;
        p->state = ST_SEQ;
        break;

    case ST_SEQ:
        p->frame.seq = byte;
        p->state = ST_CMD;
        break;

    case ST_CMD:
        p->frame.cmd = byte;
        p->idx = 0;
        p->state = (p->frame.len > 0u) ? ST_PAYLOAD : ST_CRC_HI;
        break;

    case ST_PAYLOAD:
        p->frame.payload[p->idx++] = byte;
        if (p->idx >= p->frame.len) {
            p->state = ST_CRC_HI;
        }
        break;

    case ST_CRC_HI:
        p->crc_rx = (uint16_t)byte << 8;
        p->state = ST_CRC_LO;
        break;

    case ST_CRC_LO:
    default: {
        p->crc_rx |= byte;
        bool ok = (p->crc_rx == frame_crc(&p->frame));
        if (ok && out != NULL) {
            *out = p->frame;
        }
        proto_parser_reset(p);
        return ok ? PROTO_PARSE_FRAME : PROTO_PARSE_ERR_CRC;
    }
    }
    return PROTO_PARSE_NONE;
}
