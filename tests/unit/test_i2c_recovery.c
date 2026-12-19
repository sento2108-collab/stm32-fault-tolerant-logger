/**
 * Fake open-drain bus: a "slave" holds SDA low until it has seen a given
 * number of SCL falling edges, like a slave stuck mid-byte after an MCU reset.
 */
#include "unity.h"
#include "i2c_recovery.h"
#include "common.h"

typedef struct {
    bool scl;
    bool sda_master;
    int release_after;     /* falling edges until the slave lets go; <0 never */
    int falling_edges;
    bool stop_seen;
} fake_bus_t;

static fake_bus_t bus;

static bool slave_holds_sda(void)
{
    return bus.release_after < 0 || bus.falling_edges < bus.release_after;
}

static bool sda_line(void)
{
    return bus.sda_master && !slave_holds_sda();
}

static void scl_write(void *ctx, bool high)
{
    (void)ctx;
    if (bus.scl && !high) {
        bus.falling_edges++;
    }
    bus.scl = high;
}

static void sda_write(void *ctx, bool high)
{
    (void)ctx;
    bool before = sda_line();
    bus.sda_master = high;
    if (!before && sda_line() && bus.scl) {
        bus.stop_seen = true;            /* SDA rising while SCL high */
    }
}

static bool sda_read(void *ctx)
{
    (void)ctx;
    return sda_line();
}

static void delay_us(void *ctx, uint32_t us)
{
    (void)ctx;
    (void)us;
}

static const i2c_recovery_io_t io = { scl_write, sda_write, sda_read, delay_us, NULL };

void setUp(void)
{
    bus = (fake_bus_t){ .scl = true, .sda_master = true };
}

void tearDown(void) {}

static void test_free_bus_needs_no_clocks(void)
{
    uint8_t clocks = 99;
    bus.release_after = 0;
    TEST_ASSERT_EQUAL(ERR_OK, i2c_bus_recover(&io, &clocks));
    TEST_ASSERT_EQUAL(0, clocks);
    TEST_ASSERT_TRUE(bus.stop_seen);
}

static void test_stuck_slave_released_after_clocks(void)
{
    uint8_t clocks = 0;
    bus.release_after = 5;
    TEST_ASSERT_EQUAL(ERR_OK, i2c_bus_recover(&io, &clocks));
    TEST_ASSERT_EQUAL(5, clocks);
    TEST_ASSERT_TRUE(bus.stop_seen);
}

static void test_worst_case_nine_clocks(void)
{
    uint8_t clocks = 0;
    bus.release_after = 9;
    TEST_ASSERT_EQUAL(ERR_OK, i2c_bus_recover(&io, &clocks));
    TEST_ASSERT_EQUAL(9, clocks);
}

static void test_permanently_stuck_line_reports_bus_error(void)
{
    uint8_t clocks = 0;
    bus.release_after = -1;
    TEST_ASSERT_EQUAL(ERR_BUS, i2c_bus_recover(&io, &clocks));
    TEST_ASSERT_EQUAL(I2C_RECOVERY_MAX_CLOCKS, clocks);
    TEST_ASSERT_FALSE(bus.stop_seen);
}

static void test_null_io_rejected(void)
{
    TEST_ASSERT_EQUAL(ERR_ARG, i2c_bus_recover(NULL, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_free_bus_needs_no_clocks);
    RUN_TEST(test_stuck_slave_released_after_clocks);
    RUN_TEST(test_worst_case_nine_clocks);
    RUN_TEST(test_permanently_stuck_line_reports_bus_error);
    RUN_TEST(test_null_io_rejected);
    return UNITY_END();
}
