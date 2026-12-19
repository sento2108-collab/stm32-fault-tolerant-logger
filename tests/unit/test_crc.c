#include "unity.h"
#include "crc.h"
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_crc16_check_value(void)
{
    const char *s = "123456789";
    TEST_ASSERT_EQUAL_HEX16(0x29B1, crc16_ccitt(CRC16_INIT, s, strlen(s)));
}

static void test_crc16_chunked_equals_single_pass(void)
{
    const char *s = "123456789";
    uint16_t c = crc16_ccitt(CRC16_INIT, s, 4);
    c = crc16_ccitt(c, s + 4, 5);
    TEST_ASSERT_EQUAL_HEX16(0x29B1, c);
}

static void test_crc16_empty_returns_init(void)
{
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, crc16_ccitt(CRC16_INIT, "", 0));
}

static void test_crc8_sht31_datasheet_example(void)
{
    const uint8_t d[2] = { 0xBE, 0xEF };
    TEST_ASSERT_EQUAL_HEX8(0x92, crc8_sht31(d, 2));
}

static void test_crc8_detects_single_bit_flip(void)
{
    uint8_t d[2] = { 0x66, 0x66 };
    uint8_t good = crc8_sht31(d, 2);
    d[1] ^= 0x01;
    TEST_ASSERT_NOT_EQUAL(good, crc8_sht31(d, 2));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc16_check_value);
    RUN_TEST(test_crc16_chunked_equals_single_pass);
    RUN_TEST(test_crc16_empty_returns_init);
    RUN_TEST(test_crc8_sht31_datasheet_example);
    RUN_TEST(test_crc8_detects_single_bit_flip);
    return UNITY_END();
}
