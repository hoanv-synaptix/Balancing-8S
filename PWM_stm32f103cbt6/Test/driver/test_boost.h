/**
 * @file test_boost.h
 * @brief Unit tests for Boost driver
 */
#ifndef TEST_BOOST_H
#define TEST_BOOST_H

#include <stdint.h>

/* Test result structure */
typedef struct {
    uint32_t u32_passed;
    uint32_t u32_failed;
    uint32_t u32_total;
} test_result_t;

/* Test functions */
void test_boost_init(void);
void test_boost_start_stop(void);
void test_boost_set_power(void);
void test_boost_invalid_duty(void);

/* Run all tests */
test_result_t test_boost_run_all(void);

#endif /* TEST_BOOST_H */