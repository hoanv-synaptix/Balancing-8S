/**
 * @file test_mux.c
 * @brief Unit tests for MUX driver
 */
#include "test_mux.h"
#include "driver/mux.h"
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

void test_mux_init(void)
{
    printf("\n=== test_mux_init ===\n");

    hal_status_t e_status = MUX_Init();
    TEST_ASSERT(e_status == HAL_OK, "MUX_Init returns HAL_OK");

    /* Verify MUX is disabled initially */
    uint8_t u8_channel;
    e_status = MUX_GetCurrentChannel(&u8_channel);
    TEST_ASSERT(e_status == HAL_OK, "GetCurrentChannel returns HAL_OK");
}

void test_mux_select_channel(void)
{
    printf("\n=== test_mux_select_channel ===\n");

    /* Test all valid channels */
    for (uint8_t u8_ch = 0; u8_ch <= 7; u8_ch++) {
        hal_status_t e_status = MUX_SelectChannel(u8_ch);
        TEST_ASSERT(e_status == HAL_OK, "SelectChannel(0-7) returns HAL_OK");

        uint8_t u8_current;
        MUX_GetCurrentChannel(&u8_current);
        TEST_ASSERT(u8_current == u8_ch, "GetCurrentChannel returns selected channel");
    }
}

void test_mux_enable_disable(void)
{
    printf("\n=== test_mux_enable_disable ===\n");

    /* Select a channel first */
    MUX_SelectChannel(3);

    /* Enable MUX */
    hal_status_t e_status = MUX_Enable();
    TEST_ASSERT(e_status == HAL_OK, "MUX_Enable returns HAL_OK");

    /* Disable MUX */
    e_status = MUX_Disable();
    TEST_ASSERT(e_status == HAL_OK, "MUX_Disable returns HAL_OK");
}

void test_mux_invalid_channel(void)
{
    printf("\n=== test_mux_invalid_channel ===\n");

    /* Test out of range channels */
    TEST_ASSERT(MUX_SelectChannel(8) == MUX_INVALID_PARAM,
                "SelectChannel(8) returns INVALID_PARAM");
    TEST_ASSERT(MUX_SelectChannel(255) == MUX_INVALID_PARAM,
                "SelectChannel(255) returns INVALID_PARAM");

    /* Test null pointer */
    TEST_ASSERT(MUX_GetCurrentChannel(NULL) == MUX_INVALID_PARAM,
                "GetCurrentChannel(NULL) returns INVALID_PARAM");
}

test_result_t test_mux_run_all(void)
{
    printf("\n");
    printf("========================================\n");
    printf("  MUX Driver Unit Tests\n");
    printf("========================================\n");

    /* Reset test counters */
    s_st_result.u32_passed = 0;
    s_st_result.u32_failed = 0;
    s_st_result.u32_total = 0;

    /* Run all tests */
    test_mux_init();
    test_mux_select_channel();
    test_mux_enable_disable();
    test_mux_invalid_channel();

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