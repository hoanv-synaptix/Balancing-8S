/**
 * @file test_dcdc.c
 * @brief Unit tests for DCDC driver
 */
#include "test_dcdc.h"
#include "driver/dcdc.h"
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

void test_dcdc_init(void)
{
    printf("\n=== test_dcdc_init ===\n");

    hal_status_t e_status = DCDC_Init(NULL);
    TEST_ASSERT(e_status == DCDC_OK, "DCDC_Init(NULL) returns DCDC_OK");

    /* Check initial state */
    uint8_t u8_state;
    e_status = DCDC_GetState(&u8_state);
    TEST_ASSERT(e_status == DCDC_OK, "GetState returns DCDC_OK");
    TEST_ASSERT(u8_state == DCDC_STATE_DISABLE,
                "Initial state is DISABLE");
}

void test_dcdc_start_stop(void)
{
    printf("\n=== test_dcdc_start_stop ===\n");

    /* Initialize first */
    DCDC_Init(NULL);

    /* Start DCDC */
    hal_status_t e_status = DCDC_Start();
    TEST_ASSERT(e_status == DCDC_OK, "DCDC_Start returns DCDC_OK");

    uint8_t u8_state;
    DCDC_GetState(&u8_state);
    TEST_ASSERT(u8_state == DCDC_STATE_ENABLE,
                "State is ENABLE after start");

    /* Stop DCDC */
    e_status = DCDC_Stop();
    TEST_ASSERT(e_status == DCDC_OK, "DCDC_Stop returns DCDC_OK");

    DCDC_GetState(&u8_state);
    TEST_ASSERT(u8_state == DCDC_STATE_DISABLE,
                "State is DISABLE after stop");
}

void test_dcdc_set_power(void)
{
    printf("\n=== test_dcdc_set_power ===\n");

    /* Initialize first */
    DCDC_Init(NULL);

    /* Test valid duty cycles */
    hal_status_t e_status;

    e_status = DCDC_SetPower(25);
    TEST_ASSERT(e_status == DCDC_OK, "SetPower(25) returns DCDC_OK");
    TEST_ASSERT(DCDC_GetPower() == 25, "GetPower returns 25");

    e_status = DCDC_SetPower(50);
    TEST_ASSERT(e_status == DCDC_OK, "SetPower(50) returns DCDC_OK");
    TEST_ASSERT(DCDC_GetPower() == 50, "GetPower returns 50");

    e_status = DCDC_SetPower(90);
    TEST_ASSERT(e_status == DCDC_OK, "SetPower(90) returns DCDC_OK");
    TEST_ASSERT(DCDC_GetPower() == 90, "GetPower returns 90");
}

void test_dcdc_read_voltage(void)
{
    printf("\n=== test_dcdc_read_voltage ===\n");

    DCDC_Init(NULL);

    uint32_t u32_voltage;
    hal_status_t e_status = DCDC_ReadVoltage(&u32_voltage);
    TEST_ASSERT(e_status == DCDC_OK, "ReadVoltage returns DCDC_OK");

    /* Voltage should be reasonable range */
    TEST_ASSERT(u32_voltage > 0, "Voltage > 0");
    TEST_ASSERT(u32_voltage < 20000, "Voltage < 20V");
}

void test_dcdc_read_current(void)
{
    printf("\n=== test_dcdc_read_current ===\n");

    DCDC_Init(NULL);

    int32_t s32_current;
    hal_status_t e_status = DCDC_ReadCurrent(&s32_current);
    TEST_ASSERT(e_status == DCDC_OK, "ReadCurrent returns DCDC_OK");

    /* Current can be positive or negative depending on direction */
    (void)s32_current;  /* Value may vary */
}

void test_dcdc_invalid_duty(void)
{
    printf("\n=== test_dcdc_invalid_duty ===\n");

    DCDC_Init(NULL);

    /* Test out of range duty cycles */
    TEST_ASSERT(DCDC_SetPower(0) == DCDC_INVALID_PARAM,
                "SetPower(0) returns INVALID_PARAM");
    TEST_ASSERT(DCDC_SetPower(4) == DCDC_INVALID_PARAM,
                "SetPower(4) returns INVALID_PARAM");
    TEST_ASSERT(DCDC_SetPower(91) == DCDC_INVALID_PARAM,
                "SetPower(91) returns INVALID_PARAM");
    TEST_ASSERT(DCDC_SetPower(100) == DCDC_INVALID_PARAM,
                "SetPower(100) returns INVALID_PARAM");

    /* Test null pointer */
    TEST_ASSERT(DCDC_GetState(NULL) == DCDC_INVALID_PARAM,
                "GetState(NULL) returns INVALID_PARAM");
    TEST_ASSERT(DCDC_ReadVoltage(NULL) == DCDC_INVALID_PARAM,
                "ReadVoltage(NULL) returns INVALID_PARAM");
    TEST_ASSERT(DCDC_ReadCurrent(NULL) == DCDC_INVALID_PARAM,
                "ReadCurrent(NULL) returns INVALID_PARAM");
}

void test_dcdc_fault_detection(void)
{
    printf("\n=== test_dcdc_fault_detection ===\n");

    DCDC_Init(NULL);

    /* Fault check should work */
    bool b_fault = DCDC_CheckFault();
    TEST_ASSERT(b_fault == false, "No fault initially");

    /* Clear fault should work */
    DCDC_ClearFault();
    /* Should not crash - basic sanity check */
}

test_result_t test_dcdc_run_all(void)
{
    printf("\n");
    printf("========================================\n");
    printf("  DCDC Driver Unit Tests\n");
    printf("========================================\n");

    /* Reset test counters */
    s_st_result.u32_passed = 0;
    s_st_result.u32_failed = 0;
    s_st_result.u32_total = 0;

    /* Run all tests */
    test_dcdc_init();
    test_dcdc_start_stop();
    test_dcdc_set_power();
    test_dcdc_read_voltage();
    test_dcdc_read_current();
    test_dcdc_invalid_duty();
    test_dcdc_fault_detection();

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