#include "unity.h"
#include "ring_buffer.h"
#include "common.h"

static ring_buffer_t rb;
static uint8_t storage[16];

void setUp(void)
{
    TEST_ASSERT_EQUAL(ERR_OK, rb_init(&rb, storage, sizeof(storage)));
}

void tearDown(void) {}

static void test_rejects_non_power_of_two(void)
{
    ring_buffer_t r;
    uint8_t s[12];
    TEST_ASSERT_EQUAL(ERR_ARG, rb_init(&r, s, sizeof(s)));
    TEST_ASSERT_EQUAL(ERR_ARG, rb_init(&r, NULL, 16));
}

static void test_write_then_read_preserves_order(void)
{
    const uint8_t in[5] = { 1, 2, 3, 4, 5 };
    uint8_t out[5] = { 0 };
    TEST_ASSERT_EQUAL(5, rb_write(&rb, in, 5));
    TEST_ASSERT_EQUAL(5, rb_count(&rb));
    TEST_ASSERT_EQUAL(5, rb_read(&rb, out, sizeof(out)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, 5);
    TEST_ASSERT_EQUAL(0, rb_count(&rb));
}

static void test_full_buffer_counts_overflow(void)
{
    uint8_t in[20];
    for (int i = 0; i < 20; i++) {
        in[i] = (uint8_t)i;
    }
    TEST_ASSERT_EQUAL(16, rb_write(&rb, in, 20));   /* all 16 slots usable */
    TEST_ASSERT_EQUAL(0, rb_free(&rb));
    TEST_ASSERT_EQUAL_UINT32(4, rb.overflow);
}

static void test_wraps_around_storage_end(void)
{
    uint8_t tmp[12] = { 0 };
    uint8_t out[10];
    const uint8_t in[10] = { 10, 11, 12, 13, 14, 15, 16, 17, 18, 19 };
    rb_write(&rb, tmp, 12);
    rb_read(&rb, tmp, 12);                 /* indices now at 12 */
    TEST_ASSERT_EQUAL(10, rb_write(&rb, in, 10));
    TEST_ASSERT_EQUAL(10, rb_read(&rb, out, 10));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, 10);
}

static void test_index_wrap_at_65536(void)
{
    const uint8_t in[4] = { 0xAA, 0xBB, 0xCC, 0xDD };
    uint8_t out[4];
    rb.head = 65534;
    rb.tail = 65534;
    TEST_ASSERT_EQUAL(4, rb_write(&rb, in, 4));
    TEST_ASSERT_EQUAL(4, rb_count(&rb));
    TEST_ASSERT_EQUAL(4, rb_read(&rb, out, 4));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, 4);
}

static void test_partial_read(void)
{
    const uint8_t in[6] = { 1, 2, 3, 4, 5, 6 };
    uint8_t out[4];
    rb_write(&rb, in, 6);
    TEST_ASSERT_EQUAL(4, rb_read(&rb, out, 4));
    TEST_ASSERT_EQUAL(2, rb_count(&rb));
    rb_flush(&rb);
    TEST_ASSERT_EQUAL(0, rb_count(&rb));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rejects_non_power_of_two);
    RUN_TEST(test_write_then_read_preserves_order);
    RUN_TEST(test_full_buffer_counts_overflow);
    RUN_TEST(test_wraps_around_storage_end);
    RUN_TEST(test_index_wrap_at_65536);
    RUN_TEST(test_partial_read);
    return UNITY_END();
}
