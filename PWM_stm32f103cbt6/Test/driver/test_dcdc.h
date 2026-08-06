/**
 * @file test_dcdc.h
 * @brief Unit tests for DCDC driver
 */
#ifndef TEST_DCDC_H
#define TEST_DCDC_H

#include <stdint.h>

/* Test result structure */
typedef struct {
    uint32_t u32_passed;
    uint32_t u32_failed;
    uint32_t u32_total;
} test_result_t;

/* Test functions */
void test_dcdc_init(void);
void test_dcdc_start_stop(void);
void test_dcdc_set_power(void);
void test_dcdc_read_voltage(void);
void test_dcdc_read_current(void);
void test_dcdc_invalid_duty(void);
void test_dcdc_fault_detection(void);

/* Run all tests */
test_result_t test_dcdc_run_all(void);

#endif /* TEST_DCDC_H */