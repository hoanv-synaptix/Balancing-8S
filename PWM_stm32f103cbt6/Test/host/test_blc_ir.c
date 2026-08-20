#include "blc_ir.h"

#include <stdio.h>
#include <stdlib.h>

static void fail(const char *message, unsigned line)
{
    fprintf(stderr, "FAIL line %u: %s\n", line, message);
    exit(EXIT_FAILURE);
}

#define CHECK(condition, message) \
    do { if (!(condition)) fail((message), __LINE__); } while (0)

static void test_valid_median_and_loaded_voltage(void)
{
    const uint16_t loaded[BLC_IR_SAMPLE_COUNT] =
        {219U, 220U, 221U, 220U, 222U, 220U, 220U, 220U};
    const int32_t current[BLC_IR_SAMPLE_COUNT] =
        {1790, 1800, 1810, 1800, 1800, 1800, 1800, 1800};
    const BLC_IrRecord_t *record;

    BLC_Ir_Init();
    CHECK(BLC_Ir_SetConfig(86U, BLC_IR_TEST_MIN_CURRENT_MA),
          "IR config accepted");
    BLC_Ir_Evaluate(1U, loaded, current, BLC_IR_SAMPLE_COUNT,
                    3301000U, 123U, 7U, BLC_IR_FLAG_NONE);
    record = BLC_Ir_GetRecord(1U);
    CHECK(record != NULL && record->valid, "valid IR record");
    CHECK(record->vrc_loaded_raw == 220U, "loaded median");
    CHECK(record->vrc_loaded_mv == 177U, "loaded voltage");
    CHECK(record->current_ma == 1800, "current median");
    CHECK(record->resistance_mohm == 11, "mOhm rounded result");
    CHECK(record->vrc_span_mv > 0U, "span retained for debug");
}

static void test_invalid_cases_keep_record_nonfatal(void)
{
    const uint16_t loaded[BLC_IR_SAMPLE_COUNT] =
        {220U, 220U, 220U, 220U, 220U, 220U, 220U, 220U};
    int32_t current[BLC_IR_SAMPLE_COUNT] =
        {99, 99, 99, 99, 99, 99, 99, 99};
    const BLC_IrRecord_t *record;

    BLC_Ir_Evaluate(1U, loaded, current, BLC_IR_SAMPLE_COUNT,
                    3301000U, 124U, 8U, BLC_IR_FLAG_NONE);
    record = BLC_Ir_GetRecord(1U);
    CHECK(record != NULL && !record->valid, "low current invalidates only IR");
    CHECK((record->flags & BLC_IR_FLAG_CURRENT_TOO_LOW) != 0U,
          "low-current flag");

    {
        const uint16_t zero_loaded[BLC_IR_SAMPLE_COUNT] = {0};
        current[0] = 1000;
        BLC_Ir_Evaluate(1U, zero_loaded, current, BLC_IR_SAMPLE_COUNT,
                        3301000U, 125U, 9U, BLC_IR_FLAG_NONE);
        record = BLC_Ir_GetRecord(1U);
        CHECK(!record->valid &&
              (record->flags & BLC_IR_FLAG_NON_POSITIVE_VRC) != 0U,
              "zero loaded voltage invalid");
    }

    BLC_Ir_Evaluate(1U, loaded, current, BLC_IR_SAMPLE_COUNT,
                    3301000U, 126U, 10U, BLC_IR_FLAG_LOADED_ADC);
    record = BLC_Ir_GetRecord(1U);
    CHECK(!record->valid &&
          (record->flags & BLC_IR_FLAG_LOADED_ADC) != 0U,
          "ADC error invalid");

    {
        uint16_t rail_loaded[BLC_IR_SAMPLE_COUNT] =
            {0U, 220U, 220U, 220U, 220U, 220U, 220U, 220U};
        BLC_Ir_Evaluate(1U, rail_loaded, current, BLC_IR_SAMPLE_COUNT,
                        3301000U, 127U, 11U, BLC_IR_FLAG_NONE);
        record = BLC_Ir_GetRecord(1U);
        CHECK(!record->valid &&
              (record->flags & BLC_IR_FLAG_ADC_RAIL) != 0U,
              "ADC rail invalid");
    }
}

int main(void)
{
    test_valid_median_and_loaded_voltage();
    test_invalid_cases_keep_record_nonfatal();
    puts("BLC IR host tests: PASS");
    return EXIT_SUCCESS;
}
