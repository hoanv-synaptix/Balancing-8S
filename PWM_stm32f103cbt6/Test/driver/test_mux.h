/**
 * @file test_mux.h
 * @brief Unit tests for MUX driver
 */
#ifndef TEST_MUX_H
#define TEST_MUX_H

#include <stdint.h>

/* Test result structure */
typedef struct {
    uint32_t u32_passed;
    uint32_t u32_failed;
    uint32_t u32_total;
} test_result_t;

/* Test functions */
void test_mux_init(void);
void test_mux_select_channel(void);
void test_mux_enable_disable(void);
void test_mux_invalid_channel(void);

/* Run all tests */
test_result_t test_mux_run_all(void);

#endif /* TEST_MUX_H */