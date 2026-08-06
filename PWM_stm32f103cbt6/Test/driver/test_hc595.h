/**
 * @file test_hc595.h
 * @brief Unit tests for HC595 driver
 */
#ifndef TEST_HC595_H
#define TEST_HC595_H

#include <stdint.h>
#include <stdbool.h>

/* Test result structure */
typedef struct {
    uint32_t u32_passed;
    uint32_t u32_failed;
    uint32_t u32_total;
} test_result_t;

/* Mock functions for testing */
void test_hc595_init_mock(void);
bool test_hc595_verify_output(uint8_t u8_expected_byte1, uint8_t u8_expected_byte2);

/* Test functions */
void test_hc595_init(void);
void test_hc595_reset(void);
void test_hc595_select_cell_meas(void);
void test_hc595_select_cell_bal(void);
void test_hc595_enable_balance(void);
void test_hc595_disable_balance(void);
void test_hc595_invalid_cell(void);

/* Run all tests */
test_result_t test_hc595_run_all(void);

#endif /* TEST_HC595_H */