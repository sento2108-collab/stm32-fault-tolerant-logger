#include "unity.h"
#include "supervisor.h"
#include "common.h"

static supervisor_t sv;

void setUp(void)
{
    supervisor_init(&sv);
    TEST_ASSERT_EQUAL(ERR_OK, supervisor_register(&sv, 0, "Sensor", 100, 0));
    TEST_ASSERT_EQUAL(ERR_OK, supervisor_register(&sv, 1, "Storage", 100, 0));
}

void tearDown(void) {}

static void test_register_validates_arguments(void)
{
    TEST_ASSERT_EQUAL(ERR_ARG, supervisor_register(&sv, SUPERVISOR_MAX_TASKS, "x", 10, 0));
    TEST_ASSERT_EQUAL(ERR_ARG, supervisor_register(&sv, 2, "x", 0, 0));
}

static void test_all_ok_within_deadline(void)
{
    TEST_ASSERT_EQUAL(SUPERVISOR_ALL_OK, supervisor_check(&sv, 100));
}

static void test_missing_heartbeat_is_reported(void)
{
    supervisor_heartbeat(&sv, 1, 90);
    TEST_ASSERT_EQUAL(0, supervisor_check(&sv, 150));
    TEST_ASSERT_EQUAL_STRING("Sensor", supervisor_name(&sv, 0));
}

static void test_most_overdue_task_is_blamed(void)
{
    /* Sensor hung at t=0; Storage starved later (last beat t=50). */
    supervisor_heartbeat(&sv, 1, 50);
    TEST_ASSERT_EQUAL(0, supervisor_check(&sv, 400));
}

static void test_heartbeats_keep_tasks_alive(void)
{
    for (uint32_t t = 0; t < 1000; t += 50) {
        supervisor_heartbeat(&sv, 0, t);
        supervisor_heartbeat(&sv, 1, t);
        TEST_ASSERT_EQUAL(SUPERVISOR_ALL_OK, supervisor_check(&sv, t + 40));
    }
}

static void test_tick_counter_wraparound(void)
{
    uint32_t t0 = 0xFFFFFFF0u;
    supervisor_heartbeat(&sv, 0, t0);
    supervisor_heartbeat(&sv, 1, t0);
    TEST_ASSERT_EQUAL(SUPERVISOR_ALL_OK, supervisor_check(&sv, t0 + 50u)); /* wrapped */
    TEST_ASSERT_NOT_EQUAL(SUPERVISOR_ALL_OK, supervisor_check(&sv, t0 + 200u));
}

static void test_unknown_name(void)
{
    TEST_ASSERT_EQUAL_STRING("?", supervisor_name(&sv, 5));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_register_validates_arguments);
    RUN_TEST(test_all_ok_within_deadline);
    RUN_TEST(test_missing_heartbeat_is_reported);
    RUN_TEST(test_most_overdue_task_is_blamed);
    RUN_TEST(test_heartbeats_keep_tasks_alive);
    RUN_TEST(test_tick_counter_wraparound);
    RUN_TEST(test_unknown_name);
    return UNITY_END();
}
