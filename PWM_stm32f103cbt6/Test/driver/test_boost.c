/**
 * @file test_boost.c
 * @brief Unit tests for Boost driver
 */
#include "test_boost.h"
#include "driver/boost.h"
#include <stdio.h>

/* Test counters */
static test_result_t s_st_result = {0, 0, 0};

#define TEST_ASSERT(cond, msg) do { \
    s_st_result.u32_total++; \
    if (cond) { \
        s_st_result.u32_passed++; \
        printf("[PASS] %s\n", msg); \
    } else { \
        s_st_result.u32_failed++; \
        printf("[FAIL] %s\n", msg); \
    } \
} while(0)

void test_boost_init(void)
{
    printf("\n=== test_boost_init ===\n");

    hal_status_t e_status = BOOST_Init(NULL);
    TEST_ASSERT(e_status == BOOST_OK, "BOOST_Init(NULL) returns BOOST_OK");

    /* Check initial state */
    uint8_t u8_state;
    e_status = BOOST_GetState(&u8_state);
    TEST_ASSERT(e_status == BOOST_OK, "GetState returns BOOST_OK");
    TEST_ASSERT(u8_state == BOOST_STATE_DISABLE,
                "Initial state is DISABLE");
}

void test_boost_start_stop(void)
{
    printf("\n=== test_boost_start_stop ===\n");

    /* Initialize first */
    BOOST_Init(NULL);

    /* Start Boost */
    hal_status_t e_status = BOOST_Start();
    TEST_ASSERT(e_status == BOOST_OK, "BOOST_Start returns BOOST_OK");

    uint8_t u8_state;
    BOOST_GetState(&u8_state);
    TEST_ASSERT(u8_state == BOOST_STATE_ENABLE,
                "State is ENABLE after start");

    /* Stop Boost */
    e_status = BOOST_Stop();
    TEST_ASSERT(e_status == BOOST_OK, "BOOST_Stop returns BOOST_OK");

    BOOST_GetState(&u8_state);
    TEST_ASSERT(u8_state == BOOST_STATE_DISABLE,
                "State is DISABLE after stop");
}

void test_boost_set_power(void)
{
    printf("\n=== test_boost_set_power ===\n");

    /* Initialize first */
    BOOST_Init(NULL);

    /* Test valid duty cycles */
    hal_status_t e_status;

    e_status = BOOST_SetPower(50);
    TEST_ASSERT(e_status == BOOST_OK, "SetPower(50) returns BOOST_OK");
    TEST_ASSERT(BOOST_GetPower() == 50, "GetPower returns 50");

    e_status = BOOST_SetPower(75);
    TEST_ASSERT(e_status == BOOST_OK, "SetPower(75) returns BOOST_OK");
    TEST_ASSERT(BOOST_GetPower() == 75, "GetPower returns 75");

    e_status = BOOST_SetPower(90);
    TEST_ASSERT(e_status == BOOST_OK, "SetPower(90) returns BOOST_OK");
    TEST_ASSERT(BOOST_GetPower() == 90, "GetPower returns 90");
}

void test_boost_invalid_duty(void)
{
    printf("\n=== test_boost_invalid_duty ===\n");

    BOOST_Init(NULL);

    /* Test out of range duty cycles */
    TEST_ASSERT(BOOST_SetPower(5) == BOOST_INVALID_PARAM,
                "SetPower(5) returns INVALID_PARAM (min 10%)");
    TEST_ASSERT(BOOST_SetPower(9) == BOOST_INVALID_PARAM,
                "SetPower(9) returns INVALID_PARAM");
    TEST_ASSERT(BOOST_SetPower(91) == BOOST_INVALID_PARAM,
                "SetPower(91) returns INVALID_PARAM (max 90%)");
    TEST_ASSERT(BOOST_SetPower(100) == BOOST_INVALID_PARAM,
                "SetPower(100) returns INVALID_PARAM");

    /* Test null pointer */
    TEST_ASSERT(BOOST_GetState(NULL) == BOOST_INVALID_PARAM,
                "GetState(NULL) returns INVALID_PARAM");
}

test_result_t test_boost_run_all(void)
{
    printf("\n");
    printf("========================================\n");
    printf("  Boost Driver Unit Tests\n");
    printf("========================================\n");

    /* Reset test counters */
    s_st_result.u32_passed = 0;
    s_st_result.u32_failed = 0;
    s_st_result.u32_total = 0;

    /* Run all tests */
    test_boost_init();
    test_boost_start_stop();
    test_boost_set_power();
    test_boost_invalid_duty();

    /* Print summary */
    printf("\n");
    printf("========================================\n");
    printf("  Test Summary\n");
    printf("========================================\n");
    printf("  Passed: %lu / %lu\n",
           (unsigned long)s_st_result.u32_passed,
           (unsigned long)s_st_result.u32_total);
    printf("  Failed: %lu / %lu\n",
           (unsigned long)s_st_result.u32_failed,
           (unsigned long)s_st_result.u32_total);
    printf("========================================\n");

    return s_st_result;
}