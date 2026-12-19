#include "unity.h"
#include "protocol.h"
#include <string.h>

static proto_parser_t parser;

void setUp(void)
{
    proto_parser_reset(&parser);
}

void tearDown(void) {}

/* Feed a buffer; return the last non-NONE result and the frame. */
static proto_parse_result_t feed_all(const uint8_t *buf, size_t len, proto_frame_t *out)
{
    proto_parse_result_t last = PROTO_PARSE_NONE;
    for (size_t i = 0; i < len; i++) {
        proto_parse_result_t r = proto_parser_feed(&parser, buf[i], out);
        if (r != PROTO_PARSE_NONE) {
            last = r;
        }
    }
    return last;
}

static void test_encode_ping_matches_reference_vector(void)
{
    /* CRC computed independently in Python: crc16_ccitt([00 01 00]) = 0xFFAD */
    const uint8_t expected[] = { 0xA5, 0x00, 0x01, 0x00, 0xFF, 0xAD };
    proto_frame_t f = { .cmd = PROTO_CMD_PING, .seq = 1, .len = 0 };
    uint8_t out[PROTO_MAX_FRAME];
    TEST_ASSERT_EQUAL(sizeof(expected), proto_encode(&f, out, sizeof(out)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, out, sizeof(expected));
}

static void test_decode_set_interval_reference_vector(void)
{
    const uint8_t wire[] = { 0xA5, 0x02, 0x07, 0x02, 0x3C, 0x00, 0x2A, 0x3A };
    proto_frame_t f;
    TEST_ASSERT_EQUAL(PROTO_PARSE_FRAME, feed_all(wire, sizeof(wire), &f));
    TEST_ASSERT_EQUAL_HEX8(PROTO_CMD_SET_INTERVAL, f.cmd);
    TEST_ASSERT_EQUAL(7, f.seq);
    TEST_ASSERT_EQUAL(2, f.len);
    TEST_ASSERT_EQUAL_HEX8(0x3C, f.payload[0]);
}

static void test_roundtrip_max_payload(void)
{
    proto_frame_t in = { .cmd = 0x42, .seq = 200, .len = PROTO_MAX_PAYLOAD };
    for (unsigned i = 0; i < PROTO_MAX_PAYLOAD; i++) {
        in.payload[i] = (uint8_t)(i * 7u);
    }
    uint8_t wire[PROTO_MAX_FRAME];
    size_t n = proto_encode(&in, wire, sizeof(wire));
    TEST_ASSERT_EQUAL(PROTO_MAX_FRAME, n);

    proto_frame_t out;
    TEST_ASSERT_EQUAL(PROTO_PARSE_FRAME, feed_all(wire, n, &out));
    TEST_ASSERT_EQUAL(in.cmd, out.cmd);
    TEST_ASSERT_EQUAL(in.seq, out.seq);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.payload, out.payload, PROTO_MAX_PAYLOAD);
}

static void test_garbage_before_sof_is_ignored(void)
{
    uint8_t wire[16] = { 0x00, 0x13, 0x37, 0xFF };
    proto_frame_t f = { .cmd = PROTO_CMD_GET_STATUS, .seq = 9, .len = 0 };
    size_t n = proto_encode(&f, &wire[4], sizeof(wire) - 4);
    proto_frame_t out;
    TEST_ASSERT_EQUAL(PROTO_PARSE_FRAME, feed_all(wire, n + 4, &out));
    TEST_ASSERT_EQUAL(9, out.seq);
}

static void test_bad_crc_rejected_then_parser_recovers(void)
{
    proto_frame_t f = { .cmd = PROTO_CMD_GET_STATUS, .seq = 3, .len = 1, .payload = { 0x55 } };
    uint8_t bad[16];
    uint8_t good[16];
    size_t n = proto_encode(&f, bad, sizeof(bad));
    memcpy(good, bad, n);
    bad[4] ^= 0x80;                                 /* corrupt payload */

    proto_frame_t out;
    TEST_ASSERT_EQUAL(PROTO_PARSE_ERR_CRC, feed_all(bad, n, &out));
    TEST_ASSERT_FALSE(proto_parser_busy(&parser));
    TEST_ASSERT_EQUAL(PROTO_PARSE_FRAME, feed_all(good, n, &out));
    TEST_ASSERT_EQUAL(3, out.seq);
}

static void test_oversized_len_rejected(void)
{
    const uint8_t wire[] = { 0xA5, PROTO_MAX_PAYLOAD + 1 };
    TEST_ASSERT_EQUAL(PROTO_PARSE_ERR_LEN, feed_all(wire, sizeof(wire), NULL));
    TEST_ASSERT_FALSE(proto_parser_busy(&parser));
}

static void test_encode_rejects_small_buffer(void)
{
    proto_frame_t f = { .cmd = 1, .seq = 1, .len = 10 };
    uint8_t out[15];
    TEST_ASSERT_EQUAL(0, proto_encode(&f, out, sizeof(out)));
}

static void test_busy_flag_tracks_partial_frame(void)
{
    TEST_ASSERT_FALSE(proto_parser_busy(&parser));
    proto_parser_feed(&parser, PROTO_SOF, NULL);
    TEST_ASSERT_TRUE(proto_parser_busy(&parser));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_encode_ping_matches_reference_vector);
    RUN_TEST(test_decode_set_interval_reference_vector);
    RUN_TEST(test_roundtrip_max_payload);
    RUN_TEST(test_garbage_before_sof_is_ignored);
    RUN_TEST(test_bad_crc_rejected_then_parser_recovers);
    RUN_TEST(test_oversized_len_rejected);
    RUN_TEST(test_encode_rejects_small_buffer);
    RUN_TEST(test_busy_flag_tracks_partial_frame);
    return UNITY_END();
}
