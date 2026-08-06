/**
 * @file test_all.h
 * @brief Test runner - runs all driver unit tests
 */
#ifndef TEST_ALL_H
#define TEST_ALL_H

#include <stdint.h>

/* Forward declarations */
typedef struct {
    uint32_t u32_passed;
    uint32_t u32_failed;
    uint32_t u32_total;
} test_result_t;

/* Test runner functions */
void test_run_all(void);
test_result_t test_get_summary(void);

#endif /* TEST_ALL_H */