#include "blc_ir.h"

#include <stddef.h>

static BLC_IrConfig_t s_config;
static BLC_IrRecord_t s_records[BLC_IR_CELL_COUNT];
static uint32_t s_scan_generation;

static uint16_t median_u16(const uint16_t *values, uint8_t count)
{
    uint16_t sorted[BLC_IR_SAMPLE_COUNT];

    for (uint8_t i = 0U; i < count; ++i) {
        sorted[i] = values[i];
    }
    for (uint8_t i = 1U; i < count; ++i) {
        const uint16_t value = sorted[i];
        uint8_t j = i;
        while (j > 0U && sorted[j - 1U] > value) {
            sorted[j] = sorted[j - 1U];
            --j;
        }
        sorted[j] = value;
    }
    return sorted[count / 2U];
}

static int32_t median_i32(const int32_t *values, uint8_t count)
{
    int32_t sorted[BLC_IR_SAMPLE_COUNT];

    for (uint8_t i = 0U; i < count; ++i) {
        sorted[i] = values[i];
    }
    for (uint8_t i = 1U; i < count; ++i) {
        const int32_t value = sorted[i];
        uint8_t j = i;
        while (j > 0U && sorted[j - 1U] > value) {
            sorted[j] = sorted[j - 1U];
            --j;
        }
        sorted[j] = value;
    }
    return sorted[count / 2U];
}

static uint16_t raw_to_mv(uint16_t raw, uint32_t vdda_uv)
{
    return (uint16_t)(((uint64_t)raw * (vdda_uv / 1000U) + 2047U) / 4095U);
}

void BLC_Ir_Init(void)
{
    s_config.gain_x10 = BLC_IR_VRC_GAIN_X10_DEFAULT;
    s_config.min_current_ma = BLC_IR_MIN_CURRENT_MA_DEFAULT;
    s_scan_generation = 0U;
    for (uint8_t i = 0U; i < BLC_IR_CELL_COUNT; ++i) {
        s_records[i] = (BLC_IrRecord_t){0};
    }
}

bool BLC_Ir_SetConfig(uint32_t gain_x10, uint32_t min_current_ma)
{
    if (gain_x10 < BLC_IR_VRC_GAIN_X10_MIN ||
        gain_x10 > BLC_IR_VRC_GAIN_X10_MAX ||
        min_current_ma < BLC_IR_MIN_CURRENT_MA_MIN ||
        min_current_ma > BLC_IR_MIN_CURRENT_MA_MAX) {
        return false;
    }
    s_config.gain_x10 = (uint16_t)gain_x10;
    s_config.min_current_ma = (uint16_t)min_current_ma;
    return true;
}

const BLC_IrConfig_t *BLC_Ir_GetConfig(void)
{
    return &s_config;
}

const BLC_IrRecord_t *BLC_Ir_GetRecord(uint8_t cell)
{
    return (cell >= 1U && cell <= BLC_IR_CELL_COUNT) ?
           &s_records[cell - 1U] : NULL;
}

void BLC_Ir_Invalidate(uint8_t cell, uint32_t flags, uint32_t timestamp_ms,
                       uint32_t pulse_id)
{
    BLC_IrRecord_t *record;
    if (cell < 1U || cell > BLC_IR_CELL_COUNT) {
        return;
    }
    record = &s_records[cell - 1U];
    record->valid = false;
    record->flags = flags;
    record->timestamp_ms = timestamp_ms;
    record->pulse_id = pulse_id;
    record->sample_count = 0U;
}

void BLC_Ir_Evaluate(uint8_t cell, const uint16_t *loaded_raw,
                     const int32_t *current_ma,
                     uint8_t sample_count, uint32_t vdda_uv,
                     uint32_t timestamp_ms, uint32_t pulse_id,
                     uint32_t preexisting_flags)
{
    BLC_IrRecord_t *record;
    uint16_t raw_min;
    uint16_t raw_max;
    uint32_t flags = preexisting_flags;

    if (cell < 1U || cell > BLC_IR_CELL_COUNT || loaded_raw == NULL ||
        current_ma == NULL || vdda_uv == 0U) {
        BLC_Ir_Invalidate(cell, flags | BLC_IR_FLAG_SAMPLE_INCOMPLETE,
                          timestamp_ms, pulse_id);
        return;
    }
    record = &s_records[cell - 1U];
    record->valid = false;
    record->flags = flags;
    record->timestamp_ms = timestamp_ms;
    record->pulse_id = pulse_id;
    record->sample_count = sample_count;

    if (sample_count != BLC_IR_SAMPLE_COUNT) {
        record->flags |= BLC_IR_FLAG_SAMPLE_INCOMPLETE;
        return;
    }
    raw_min = loaded_raw[0];
    raw_max = loaded_raw[0];
    for (uint8_t i = 0U; i < sample_count; ++i) {
        if (loaded_raw[i] <= BLC_IR_RAW_LOW_RAIL ||
            loaded_raw[i] >= BLC_IR_RAW_HIGH_RAIL) {
            record->flags |= BLC_IR_FLAG_ADC_RAIL;
        }
        if (loaded_raw[i] < raw_min) {
            raw_min = loaded_raw[i];
        }
        if (loaded_raw[i] > raw_max) {
            raw_max = loaded_raw[i];
        }
    }
    record->vrc_loaded_raw = median_u16(loaded_raw, sample_count);
    record->vrc_loaded_mv = raw_to_mv(record->vrc_loaded_raw, vdda_uv);
    record->vrc_span_mv = raw_to_mv((uint16_t)(raw_max - raw_min), vdda_uv);
    record->current_ma = median_i32(current_ma, sample_count);

    if (record->vrc_loaded_mv == 0U) {
        record->flags |= BLC_IR_FLAG_NON_POSITIVE_VRC;
    }
    if (record->current_ma <= 0) {
        record->flags |= BLC_IR_FLAG_CURRENT_INVALID;
    } else if (record->current_ma < (int32_t)BLC_IR_TEST_MIN_CURRENT_MA ||
               record->current_ma < (int32_t)s_config.min_current_ma) {
        record->flags |= BLC_IR_FLAG_CURRENT_TOO_LOW;
    }
    /* A high VRC rail is accepted. Use the maximum measurable ADC voltage
     * (approximately VDDA) in the normal resistance calculation. */
    if ((record->flags & ~(uint32_t)BLC_IR_FLAG_ADC_RAIL) !=
        BLC_IR_FLAG_NONE) {
        return;
    }
    record->resistance_mohm = (int32_t)(((int64_t)record->vrc_loaded_mv *
                                          10000LL +
                                          ((int64_t)s_config.gain_x10 *
                                           record->current_ma) / 2LL) /
                                         ((int64_t)s_config.gain_x10 *
                                          record->current_ma));
    if (!record->resistance_filter_valid) {
        record->resistance_filtered_mohm = record->resistance_mohm;
        record->resistance_filter_valid = true;
    } else {
        record->resistance_filtered_mohm +=
            (record->resistance_mohm - record->resistance_filtered_mohm) /
            BLC_IR_RESISTANCE_IIR_DIVISOR;
    }
    record->valid = true;
}

uint32_t BLC_Ir_GetScanGeneration(void)
{
    return s_scan_generation;
}

void BLC_Ir_CommitScan(void)
{
    if (s_scan_generation != UINT32_MAX) {
        ++s_scan_generation;
    }
}
