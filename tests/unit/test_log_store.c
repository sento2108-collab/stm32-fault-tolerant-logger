/**
 * Power-fail tests for the circular log: each "reboot" builds a fresh
 * log_store_t on the same flash contents and mounts it, exactly like a
 * real reset would.
 */
#include "unity.h"
#include "log_store.h"
#include "ram_flash.h"
#include "common.h"
#include <string.h>

#define SECTORS 3u
#define MAGIC   0xDA7Au

static uint8_t mem[SECTORS * FLASH_SECTOR_SIZE];
static ram_flash_t rf;
static log_store_t ls;

static void make_payload(uint32_t v, uint8_t p[LOG_PAYLOAD_SIZE])
{
    put_u32le(&p[0], v);
    put_u32le(&p[4], ~v);
}

static void reboot(void)
{
    ram_flash_power_on(&rf);
    TEST_ASSERT_EQUAL(ERR_OK, log_store_init(&ls, &rf.fi, 0, SECTORS, MAGIC));
    TEST_ASSERT_EQUAL(ERR_OK, log_store_mount(&ls));
}

static void append_n(uint32_t n)
{
    uint8_t p[LOG_PAYLOAD_SIZE];
    for (uint32_t i = 0; i < n; i++) {
        make_payload(ls.next_seq, p);
        TEST_ASSERT_EQUAL(ERR_OK, log_store_append(&ls, p, NULL));
    }
}

/* Walk newest -> oldest; check strictly descending seq and payload integrity. */
static uint32_t walk_all(uint32_t *newest, uint32_t *oldest)
{
    log_iter_t it;
    uint32_t seq, count = 0, prev = 0;
    uint8_t p[LOG_PAYLOAD_SIZE];

    log_store_iter_newest(&ls, &it);
    while (log_store_iter_prev(&ls, &it, &seq, p) == 1) {
        TEST_ASSERT_EQUAL_UINT32(seq, get_u32le(&p[0]));
        TEST_ASSERT_EQUAL_UINT32(~seq, get_u32le(&p[4]));
        if (count == 0) {
            *newest = seq;
        } else {
            TEST_ASSERT_EQUAL_UINT32(prev - 1u, seq);
        }
        prev = seq;
        count++;
    }
    *oldest = prev;
    return count;
}

void setUp(void)
{
    ram_flash_init(&rf, mem, sizeof(mem));
    reboot();
}

void tearDown(void) {}

static void test_init_rejects_bad_config(void)
{
    log_store_t x;
    TEST_ASSERT_EQUAL(ERR_ARG, log_store_init(&x, &rf.fi, 0, 1, MAGIC));
    TEST_ASSERT_EQUAL(ERR_ARG, log_store_init(&x, &rf.fi, 100, 2, MAGIC));
    TEST_ASSERT_EQUAL(ERR_ARG, log_store_init(&x, &rf.fi, 0, 2, 0xFFFF));
}

static void test_empty_log(void)
{
    uint32_t seq;
    uint8_t p[LOG_PAYLOAD_SIZE];
    TEST_ASSERT_EQUAL_UINT32(0, log_store_count(&ls));
    TEST_ASSERT_EQUAL(ERR_EMPTY, log_store_latest(&ls, &seq, p));
}

static void test_append_and_iterate(void)
{
    uint32_t newest, oldest;
    append_n(10);
    TEST_ASSERT_EQUAL_UINT32(10, log_store_count(&ls));
    TEST_ASSERT_EQUAL_UINT32(10, walk_all(&newest, &oldest));
    TEST_ASSERT_EQUAL_UINT32(10, newest);
    TEST_ASSERT_EQUAL_UINT32(1, oldest);
}

static void test_mount_restores_head_after_reboot(void)
{
    append_n(300);                     /* spans sector 0 -> 1 */
    reboot();
    TEST_ASSERT_EQUAL_UINT32(301, ls.next_seq);
    TEST_ASSERT_EQUAL(1, ls.head_sector);
    TEST_ASSERT_EQUAL(300 - 256, ls.head_slot);
    append_n(1);
    uint32_t seq;
    uint8_t p[LOG_PAYLOAD_SIZE];
    TEST_ASSERT_EQUAL(ERR_OK, log_store_latest(&ls, &seq, p));
    TEST_ASSERT_EQUAL_UINT32(301, seq);
}

static void test_wraparound_erases_oldest_sector(void)
{
    uint32_t newest, oldest;
    append_n(1000);                    /* 768 slots: wraps into sector 0 */
    TEST_ASSERT_EQUAL_UINT32(1, rf.erases);
    TEST_ASSERT_EQUAL_UINT32(257, ls.oldest_seq);
    TEST_ASSERT_EQUAL_UINT32(744, log_store_count(&ls));
    TEST_ASSERT_EQUAL_UINT32(744, walk_all(&newest, &oldest));
    TEST_ASSERT_EQUAL_UINT32(1000, newest);
    TEST_ASSERT_EQUAL_UINT32(257, oldest);

    reboot();
    TEST_ASSERT_EQUAL_UINT32(1001, ls.next_seq);
    TEST_ASSERT_EQUAL_UINT32(257, ls.oldest_seq);
}

static void test_many_laps_wear_every_sector_evenly(void)
{
    append_n(10 * SECTORS * LOG_SLOTS_PER_SECTOR);
    /* first lap needs no erase, every later sector entry erases once */
    TEST_ASSERT_EQUAL_UINT32(9 * SECTORS, rf.erases);
}

static void test_power_cut_during_record_write(void)
{
    uint32_t newest, oldest;
    uint8_t p[LOG_PAYLOAD_SIZE];

    append_n(5);
    ram_flash_cut_after(&rf, 7);       /* power dies after 7 of 16 bytes */
    make_payload(6, p);
    TEST_ASSERT_NOT_EQUAL(ERR_OK, log_store_append(&ls, p, NULL));

    reboot();
    TEST_ASSERT_EQUAL_UINT32(1, ls.stats.corrupt_skipped);
    TEST_ASSERT_EQUAL_UINT32(6, ls.next_seq);      /* torn record not counted */
    TEST_ASSERT_EQUAL(6, ls.head_slot);            /* torn slot is never reused */

    append_n(3);
    TEST_ASSERT_EQUAL_UINT32(8, walk_all(&newest, &oldest));
    TEST_ASSERT_EQUAL_UINT32(8, newest);
    TEST_ASSERT_EQUAL_UINT32(1, oldest);
}

static void test_power_cut_at_every_byte_of_a_record(void)
{
    for (long cut = 0; cut < (long)LOG_RECORD_SIZE; cut++) {
        uint32_t newest, oldest;
        uint8_t p[LOG_PAYLOAD_SIZE];
        setUp();
        append_n(3);
        ram_flash_cut_after(&rf, cut);
        make_payload(4, p);
        (void)log_store_append(&ls, p, NULL);
        reboot();
        append_n(1);
        uint32_t n = walk_all(&newest, &oldest);
        TEST_ASSERT_EQUAL_UINT32(4, n);           /* 1,2,3 + the new one */
        TEST_ASSERT_EQUAL_UINT32(1, oldest);
    }
}

static void test_power_cut_during_sector_erase(void)
{
    uint32_t newest, oldest;
    uint8_t p[LOG_PAYLOAD_SIZE];

    append_n(SECTORS * LOG_SLOTS_PER_SECTOR);      /* exactly full: 768 */
    ram_flash_cut_after(&rf, FLASH_SECTOR_SIZE / 2); /* erase of sector 0 dies */
    make_payload(769, p);
    TEST_ASSERT_NOT_EQUAL(ERR_OK, log_store_append(&ls, p, NULL));

    reboot();
    TEST_ASSERT_EQUAL_UINT32(769, ls.next_seq);
    TEST_ASSERT_EQUAL(0, ls.head_sector);
    TEST_ASSERT_EQUAL(0, ls.head_slot);

    append_n(1);                                   /* re-erases sector 0 */
    TEST_ASSERT_EQUAL_UINT32(769 - 257 + 1, walk_all(&newest, &oldest));
    TEST_ASSERT_EQUAL_UINT32(769, newest);
    TEST_ASSERT_EQUAL_UINT32(257, oldest);
}

static void test_floor_hides_cleared_records(void)
{
    uint32_t newest, oldest;
    append_n(20);
    log_store_set_floor(&ls, ls.next_seq);         /* CLEAR_LOG */
    TEST_ASSERT_EQUAL_UINT32(0, log_store_count(&ls));
    TEST_ASSERT_EQUAL_UINT32(0, walk_all(&newest, &oldest));
    append_n(4);
    TEST_ASSERT_EQUAL_UINT32(4, log_store_count(&ls));
    TEST_ASSERT_EQUAL_UINT32(4, walk_all(&newest, &oldest));
    TEST_ASSERT_EQUAL_UINT32(21, oldest);
}

static void test_bit_flip_in_stored_record_is_skipped(void)
{
    uint32_t newest, oldest, seq;
    uint8_t p[LOG_PAYLOAD_SIZE];
    log_iter_t it;

    append_n(5);
    mem[2 * LOG_RECORD_SIZE + 8] ^= 0x10;          /* corrupt record #3 */
    log_store_iter_newest(&ls, &it);
    TEST_ASSERT_EQUAL(1, log_store_iter_prev(&ls, &it, &seq, p));
    TEST_ASSERT_EQUAL_UINT32(5, seq);
    TEST_ASSERT_EQUAL(1, log_store_iter_prev(&ls, &it, &seq, p));
    TEST_ASSERT_EQUAL_UINT32(4, seq);
    TEST_ASSERT_EQUAL(1, log_store_iter_prev(&ls, &it, &seq, p));
    TEST_ASSERT_EQUAL_UINT32(2, seq);              /* 3 skipped */
    (void)newest;
    (void)oldest;
}

static void test_foreign_data_is_erased_before_use(void)
{
    uint32_t seq;
    uint8_t p[LOG_PAYLOAD_SIZE];
    memset(mem, 0x00, sizeof(mem));                /* not erased, no records */
    reboot();
    append_n(1);
    TEST_ASSERT_EQUAL_UINT32(1, rf.erases);
    TEST_ASSERT_EQUAL(ERR_OK, log_store_latest(&ls, &seq, p));
    TEST_ASSERT_EQUAL_UINT32(1, seq);
}

static void test_two_instances_do_not_see_each_other(void)
{
    log_store_t other;
    uint32_t seq;
    uint8_t p[LOG_PAYLOAD_SIZE];
    append_n(3);
    TEST_ASSERT_EQUAL(ERR_OK, log_store_init(&other, &rf.fi, 0, SECTORS, 0xC0F1));
    TEST_ASSERT_EQUAL(ERR_OK, log_store_mount(&other));
    TEST_ASSERT_EQUAL(ERR_EMPTY, log_store_latest(&other, &seq, p));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_rejects_bad_config);
    RUN_TEST(test_empty_log);
    RUN_TEST(test_append_and_iterate);
    RUN_TEST(test_mount_restores_head_after_reboot);
    RUN_TEST(test_wraparound_erases_oldest_sector);
    RUN_TEST(test_many_laps_wear_every_sector_evenly);
    RUN_TEST(test_power_cut_during_record_write);
    RUN_TEST(test_power_cut_at_every_byte_of_a_record);
    RUN_TEST(test_power_cut_during_sector_erase);
    RUN_TEST(test_floor_hides_cleared_records);
    RUN_TEST(test_bit_flip_in_stored_record_is_skipped);
    RUN_TEST(test_foreign_data_is_erased_before_use);
    RUN_TEST(test_two_instances_do_not_see_each_other);
    return UNITY_END();
}
