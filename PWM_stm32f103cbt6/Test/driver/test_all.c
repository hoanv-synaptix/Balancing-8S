/**
 * @file test_all.c
 * @brief Test runner - runs all driver unit tests
 */
#include "test_all.h"
#include "test_hc595.h"
#include "test_mux.h"
#include "test_dcdc.h"
#include "test_boost.h"
#include <stdio.h>

/* Test summary */
static test_result_t s_st_summary = {0, 0, 0};

/**
 * @brief Run all unit tests
 */
void test_run_all(void)
{
    test_result_t st_result;

    printf("\n");
    printf("****************************************\n");
    printf("*  Driver Unit Test Suite              *\n");
    printf("****************************************\n");

    /* Run HC595 tests */
    st_result = test_hc595_run_all();
    s_st_summary.u32_passed += st_result.u32_passed;
    s_st_summary.u32_failed += st_result.u32_failed;
    s_st_summary.u32_total += st_result.u32_total;

    /* Run MUX tests */
    st_result = test_mux_run_all();
    s_st_summary.u32_passed += st_result.u32_passed;
    s_st_summary.u32_failed += st_result.u32_failed;
    s_st_summary.u32_total += st_result.u32_total;

    /* Run DCDC tests */
    st_result = test_dcdc_run_all();
    s_st_summary.u32_passed += st_result.u32_passed;
    s_st_summary.u32_failed += st_result.u32_failed;
    s_st_summary.u32_total += st_result.u32_total;

    /* Run Boost tests */
    st_result = test_boost_run_all();
    s_st_summary.u32_passed += st_result.u32_passed;
    s_st_summary.u32_failed += st_result.u32_failed;
    s_st_summary.u32_total += st_result.u32_total;

    /* Print overall summary */
    printf("\n");
    printf("****************************************\n");
    printf("*  OVERALL TEST SUMMARY                *\n");
    printf("****************************************\n");
    printf("  Total Tests:  %lu\n", (unsigned long)s_st_summary.u32_total);
    printf("  Passed:      %lu\n", (unsigned long)s_st_summary.u32_passed);
    printf("  Failed:      %lu\n", (unsigned long)s_st_summary.u32_failed);
    printf("  Success Rate: %.1f%%\n",
           (s_st_summary.u32_total > 0) ?
           (100.0f * s_st_summary.u32_passed / s_st_summary.u32_total) : 0.0f);
    printf("****************************************\n");
}

/**
 * @brief Get test summary
 */
test_result_t test_get_summary(void)
{
    return s_st_summary;
}