#include "unity.h"
#include "sht31.h"
#include "crc.h"
#include "common.h"
#include <string.h>

static uint8_t last_cmd[2];
static uint8_t last_addr;
static uint8_t reply[6];
static int write_rc, read_rc;
static uint32_t slept_ms;

static int fake_write(void *ctx, uint8_t addr, const uint8_t *d, size_t n)
{
    (void)ctx;
    last_addr = addr;
    if (n == 2) {
        memcpy(last_cmd, d, 2);
    }
    return write_rc;
}

static int fake_read(void *ctx, uint8_t addr, uint8_t *d, size_t n)
{
    (void)ctx;
    (void)addr;
    memcpy(d, reply, n);
    return read_rc;
}

static uint32_t fake_millis(void) { return 0; }
static void fake_sleep(uint32_t ms) { slept_ms += ms; }

static const i2c_bus_t bus = { fake_write, fake_read, NULL };
static const time_if_t tm = { fake_millis, fake_sleep };
static sht31_t dev;

static void set_reply(uint16_t t_raw, uint16_t rh_raw)
{
    reply[0] = (uint8_t)(t_raw >> 8);
    reply[1] = (uint8_t)t_raw;
    reply[2] = crc8_sht31(&reply[0], 2);
    reply[3] = (uint8_t)(rh_raw >> 8);
    reply[4] = (uint8_t)rh_raw;
    reply[5] = crc8_sht31(&reply[3], 2);
}

void setUp(void)
{
    write_rc = ERR_OK;
    read_rc = ERR_OK;
    slept_ms = 0;
    TEST_ASSERT_EQUAL(ERR_OK, sht31_init(&dev, &bus, &tm, SHT31_ADDR_DEFAULT));
}

void tearDown(void) {}

static void test_conversion_endpoints(void)
{
    TEST_ASSERT_EQUAL_INT16(-4500, sht31_raw_to_centi_c(0));
    TEST_ASSERT_EQUAL_INT16(13000, sht31_raw_to_centi_c(0xFFFF));
    TEST_ASSERT_EQUAL_UINT16(0, sht31_raw_to_centi_rh(0));
    TEST_ASSERT_EQUAL_UINT16(10000, sht31_raw_to_centi_rh(0xFFFF));
}

static void test_conversion_mid_scale(void)
{
    /* 0x6666 = 26214 -> -45 + 175 * 0.4 = 25.00 degC; 0x8000 -> 50.00 %RH */
    TEST_ASSERT_EQUAL_INT16(2500, sht31_raw_to_centi_c(0x6666));
    TEST_ASSERT_EQUAL_UINT16(5000, sht31_raw_to_centi_rh(0x8000));
}

static void test_measure_sends_single_shot_command_and_waits(void)
{
    sht31_sample_t s;
    set_reply(0x6666, 0x8000);
    TEST_ASSERT_EQUAL(ERR_OK, sht31_measure(&dev, &s));
    TEST_ASSERT_EQUAL_HEX8(0x44, last_addr);
    TEST_ASSERT_EQUAL_HEX8(0x24, last_cmd[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, last_cmd[1]);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(16, slept_ms);
    TEST_ASSERT_EQUAL_INT16(2500, s.temp_centi_c);
    TEST_ASSERT_EQUAL_UINT16(5000, s.rh_centi_pct);
}

static void test_crc_error_detected_on_each_word(void)
{
    sht31_sample_t s;
    set_reply(0x6666, 0x8000);
    reply[2] ^= 0xFF;
    TEST_ASSERT_EQUAL(ERR_CRC, sht31_measure(&dev, &s));
    set_reply(0x6666, 0x8000);
    reply[4] ^= 0x01;
    TEST_ASSERT_EQUAL(ERR_CRC, sht31_measure(&dev, &s));
}

static void test_bus_errors_are_propagated(void)
{
    sht31_sample_t s;
    write_rc = ERR_NACK;
    TEST_ASSERT_EQUAL(ERR_NACK, sht31_measure(&dev, &s));
    write_rc = ERR_OK;
    read_rc = ERR_TIMEOUT;
    TEST_ASSERT_EQUAL(ERR_TIMEOUT, sht31_measure(&dev, &s));
}

static void test_soft_reset_command(void)
{
    TEST_ASSERT_EQUAL(ERR_OK, sht31_soft_reset(&dev));
    TEST_ASSERT_EQUAL_HEX8(0x30, last_cmd[0]);
    TEST_ASSERT_EQUAL_HEX8(0xA2, last_cmd[1]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_conversion_endpoints);
    RUN_TEST(test_conversion_mid_scale);
    RUN_TEST(test_measure_sends_single_shot_command_and_waits);
    RUN_TEST(test_crc_error_detected_on_each_word);
    RUN_TEST(test_bus_errors_are_propagated);
    RUN_TEST(test_soft_reset_command);
    return UNITY_END();
}
