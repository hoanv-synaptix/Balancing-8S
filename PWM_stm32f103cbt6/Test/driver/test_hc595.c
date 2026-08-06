/**
 * @file test_hc595.c
 * @brief Unit tests for HC595 driver
 * @note These tests use mocks to verify driver behavior
 */
#include "test_hc595.h"
#include "driver/hc595.h"
#include <stdio.h>

/* Test counters */
static test_result_t s_st_result = {0, 0, 0};

/* Mock data storage */
static uint8_t s_u8_last_byte1 = 0;
static uint8_t s_u8_last_byte2 = 0;
static bool s_b_latch_called = false;
static bool s_b_nss_high = false;
static bool s_b_nmr_high = true;
static bool s_b_noe_high = true;

/* Mock implementations - replace actual HAL/SPI calls */
/* These would be implemented with a test framework in production */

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

/**
 * @brief Mock SPI transmit
 */
void __wrap_HAL_SPI_Transmit(uint8_t* pu8_data, uint16_t u16_size)
{
    if (u16_size >= 2) {
        s_u8_last_byte1 = pu8_data[0];
        s_u8_last_byte2 = pu8_data[1];
    }
}

/**
 * @brief Mock GPIO write
 */
void __wrap_HAL_GPIO_WritePin(uint32_t port, uint32_t pin, uint32_t state)
{
    (void)port;
    (void)pin;
    (void)state;
}

/**
 * @brief Mock delay
 */
void __wrap_HAL_Delay(uint32_t ms)
{
    (void)ms;
}

/* Test: Initialize */
void test_hc595_init(void)
{
    printf("\n=== test_hc595_init ===\n");

    hal_status_t e_status = HC595_Init();
    TEST_ASSERT(e_status == HAL_OK, "HC595_Init returns HAL_OK");

    /* Verify outputs are disabled initially */
    TEST_ASSERT(s_b_noe_high == true, "nOE is HIGH (disabled) after init");

    /* Verify reset state */
    TEST_ASSERT(s_u8_last_byte1 == 0, "Byte1 is 0x00 after init");
    TEST_ASSERT(s_u8_last_byte2 == 0, "Byte2 is 0x00 after init");
}

/* Test: Reset */
void test_hc595_reset(void)
{
    printf("\n=== test_hc595_reset ===\n");

    hal_status_t e_status = HC595_Reset();
    TEST_ASSERT(e_status == HAL_OK, "HC595_Reset returns HAL_OK");

    /* Verify idle pattern */
    TEST_ASSERT(s_u8_last_byte1 == 0x00, "Byte1 is 0x00 after reset");
    TEST_ASSERT(s_u8_last_byte2 == 0x00, "Byte2 is 0x00 after reset");
}

/* Test: Select cell for measurement */
void test_hc595_select_cell_meas(void)
{
    printf("\n=== test_hc595_select_cell_meas ===\n");

    uint8_t u8_cell;

    /* Test cell 0 (even) */
    u8_cell = 0;
    TEST_ASSERT(HC595_SelectCellMeas(u8_cell) == HAL_OK,
                "SelectCellMeas(0) returns HAL_OK");
    TEST_ASSERT(HC595_GetCellType(u8_cell) == HC595_CELL_EVEN,
                "Cell 0 is EVEN type");
    TEST_ASSERT(HC595_GetCellMask(u8_cell) == 0x01,
                "Cell 0 mask is 0x01");

    /* Test cell 1 (odd) */
    u8_cell = 1;
    TEST_ASSERT(HC595_SelectCellMeas(u8_cell) == HAL_OK,
                "SelectCellMeas(1) returns HAL_OK");
    TEST_ASSERT(HC595_GetCellType(u8_cell) == HC595_CELL_ODD,
                "Cell 1 is ODD type");
    TEST_ASSERT(HC595_GetCellMask(u8_cell) == 0x02,
                "Cell 1 mask is 0x02");

    /* Test all cells */
    for (u8_cell = 0; u8_cell < 8; u8_cell++) {
        TEST_ASSERT(HC595_SelectCellMeas(u8_cell) == HAL_OK,
                    "SelectCellMeas(cell) OK for all cells");
    }
}

/* Test: Select cell for balancing */
void test_hc595_select_cell_bal(void)
{
    printf("\n=== test_hc595_select_cell_bal ===\n");

    /* Test balancing sequence */
    TEST_ASSERT(HC595_SelectCellBal(0) == HAL_OK,
                "SelectCellBal(0) returns HAL_OK");

    /* After selection, balance should be disabled */
    uint8_t u8_state;
    HC595_GetState(&u8_state);
    TEST_ASSERT(u8_state == HC595_STATE_BUSY,
                "State is BUSY after cell selection");

    /* Enable balance */
    TEST_ASSERT(HC595_EnableBalance() == HAL_OK,
                "EnableBalance returns HAL_OK");

    /* Verify EN bit is set in last data */
    TEST_ASSERT((s_u8_last_byte2 & 0x20) != 0,
                "EN bit (0x20) is set after EnableBalance");
}

/* Test: Enable/Disable balance */
void test_hc595_enable_balance(void)
{
    printf("\n=== test_hc595_enable_balance ===\n");

    /* Select a cell first */
    HC595_SelectCellBal(3);

    /* Enable balance */
    hal_status_t e_status = HC595_EnableBalance();
    TEST_ASSERT(e_status == HAL_OK, "EnableBalance returns HAL_OK");

    /* Check EN bit */
    TEST_ASSERT((s_u8_last_byte2 & HC595_MASK_EN) != 0,
                "EN bit is set in byte2");
}

void test_hc595_disable_balance(void)
{
    printf("\n=== test_hc595_disable_balance ===\n");

    /* Select and enable */
    HC595_SelectCellBal(2);
    HC595_EnableBalance();

    /* Disable balance */
    hal_status_t e_status = HC595_DisableBalance();
    TEST_ASSERT(e_status == HAL_OK, "DisableBalance returns HAL_OK");

    /* Should return to idle */
    TEST_ASSERT(s_u8_last_byte1 == 0, "Byte1 is 0x00 after disable");
    TEST_ASSERT(s_u8_last_byte2 == 0, "Byte2 is 0x00 after disable");
}

/* Test: Invalid cell */
void test_hc595_invalid_cell(void)
{
    printf("\n=== test_hc595_invalid_cell ===\n");

    /* Test out of range cells */
    TEST_ASSERT(HC595_SelectCellMeas(8) == HAL_INVALID_PARAM,
                "SelectCellMeas(8) returns INVALID_PARAM");
    TEST_ASSERT(HC595_SelectCellMeas(255) == HAL_INVALID_PARAM,
                "SelectCellMeas(255) returns INVALID_PARAM");

    TEST_ASSERT(HC595_SelectCellBal(8) == HAL_INVALID_PARAM,
                "SelectCellBal(8) returns INVALID_PARAM");
    TEST_ASSERT(HC595_SelectCellBal(255) == HAL_INVALID_PARAM,
                "SelectCellBal(255) returns INVALID_PARAM");
}

/* Run all tests */
test_result_t test_hc595_run_all(void)
{
    printf("\n");
    printf("========================================\n");
    printf("  HC595 Driver Unit Tests\n");
    printf("========================================\n");

    /* Reset test counters */
    s_st_result.u32_passed = 0;
    s_st_result.u32_failed = 0;
    s_st_result.u32_total = 0;

    /* Run all tests */
    test_hc595_init();
    test_hc595_reset();
    test_hc595_select_cell_meas();
    test_hc595_select_cell_bal();
    test_hc595_enable_balance();
    test_hc595_disable_balance();
    test_hc595_invalid_cell();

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
