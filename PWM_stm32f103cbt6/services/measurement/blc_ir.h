#ifndef BLC_IR_H
#define BLC_IR_H

#include <stdbool.h>
#include <stdint.h>

#define BLC_IR_CELL_COUNT                 8U
#define BLC_IR_ANSW_HIGH_TIME_MS          5UL
#define BLC_IR_POST_ANSW_DELAY_MS         5UL
#define BLC_IR_STARTUP_RAMP_MS            100UL
#define BLC_IR_SETTLE_AFTER_RAMP_MS       400UL
#define BLC_IR_SAMPLE_DELAY_MS            (BLC_IR_STARTUP_RAMP_MS + \
                                           BLC_IR_SETTLE_AFTER_RAMP_MS)
#define BLC_IR_SAMPLE_COUNT               8U
#define BLC_IR_TEST_CURRENT_MA            2000U
#define BLC_IR_TEST_MIN_CURRENT_MA        900U
#define BLC_IR_VRC_GAIN_X10_DEFAULT       86U
#define BLC_IR_MIN_CURRENT_MA_DEFAULT     BLC_IR_TEST_MIN_CURRENT_MA
#define BLC_IR_VRC_GAIN_X10_MIN           1U
#define BLC_IR_VRC_GAIN_X10_MAX           1000U
#define BLC_IR_MIN_CURRENT_MA_MIN          BLC_IR_TEST_MIN_CURRENT_MA
#define BLC_IR_MIN_CURRENT_MA_MAX          10000U
#define BLC_IR_RAW_LOW_RAIL                1U
#define BLC_IR_RAW_HIGH_RAIL               4094U
#define BLC_IR_RESISTANCE_IIR_DIVISOR      8U

typedef enum
{
    BLC_IR_FLAG_NONE = 0U,
    BLC_IR_FLAG_LOADED_ADC = (1UL << 0),
    BLC_IR_FLAG_ADC_RAIL = (1UL << 1),
    BLC_IR_FLAG_NON_POSITIVE_VRC = (1UL << 2),
    BLC_IR_FLAG_CURRENT_INVALID = (1UL << 3),
    BLC_IR_FLAG_CURRENT_TOO_LOW = (1UL << 4),
    BLC_IR_FLAG_SAMPLE_INCOMPLETE = (1UL << 5),
    BLC_IR_FLAG_CURRENT_STALE = (1UL << 6)
} BLC_IrFlag_t;

typedef struct
{
    uint16_t gain_x10;
    uint16_t min_current_ma;
} BLC_IrConfig_t;

typedef struct
{
    bool valid;
    int32_t resistance_mohm;
    int32_t resistance_filtered_mohm;
    bool resistance_filter_valid;
    uint16_t vrc_loaded_raw;
    uint16_t vrc_loaded_mv;
    int32_t current_ma;
    uint16_t vrc_span_mv;
    uint8_t sample_count;
    uint32_t flags;
    uint32_t timestamp_ms;
    uint32_t pulse_id;
} BLC_IrRecord_t;

void BLC_Ir_Init(void);
bool BLC_Ir_SetConfig(uint32_t gain_x10, uint32_t min_current_ma);
const BLC_IrConfig_t *BLC_Ir_GetConfig(void);
const BLC_IrRecord_t *BLC_Ir_GetRecord(uint8_t cell);
uint32_t BLC_Ir_GetScanGeneration(void);
void BLC_Ir_CommitScan(void);
void BLC_Ir_Invalidate(uint8_t cell, uint32_t flags, uint32_t timestamp_ms,
                       uint32_t pulse_id);
void BLC_Ir_Evaluate(uint8_t cell, const uint16_t *loaded_raw,
                     const int32_t *current_ma,
                     uint8_t sample_count, uint32_t vdda_uv,
                     uint32_t timestamp_ms, uint32_t pulse_id,
                     uint32_t preexisting_flags);

#endif
