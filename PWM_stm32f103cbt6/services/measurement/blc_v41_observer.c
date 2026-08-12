#include "blc_v41_observer.h"

#include <limits.h>

static BLC_V41_Observer_t s_observer;
static uint32_t s_last_processed_pulse_id;

static int64_t ema_i64(int64_t previous, int64_t sample, int32_t alpha)
{
    const int64_t delta = sample - previous;

    return previous + (delta * (int64_t)alpha) /
                     (int64_t)BLC_V41_EMA_DENOM;
}

static int32_t clamp_i32(int64_t value)
{
    if (value > INT32_MAX) {
        return INT32_MAX;
    }
    if (value < INT32_MIN) {
        return INT32_MIN;
    }
    return (int32_t)value;
}

void BLC_V41_Reset(void)
{
    s_observer = (BLC_V41_Observer_t){0};
    s_last_processed_pulse_id = 0U;
}

void BLC_V41_Init(void)
{
    BLC_V41_Reset();
}

void BLC_V41_ProcessRecord(const BLC_V4_PulseRecord_t *record)
{
    int64_t response_x1e9;

    if (record == NULL) {
        s_observer.rejected_count++;
        s_observer.quality_valid = false;
        s_observer.last_learning_flags = BLC_V4_FLAG_SCAN_INVALID;
        return;
    }
    if (record->pulse_id == 0U ||
        record->pulse_id == s_last_processed_pulse_id) {
        return;
    }
    s_last_processed_pulse_id = record->pulse_id;

    if (!record->response_valid || record->charge.q_mA_us <= 0 ||
        record->learning_flags != BLC_V4_FLAG_NONE) {
        s_observer.rejected_count++;
        s_observer.quality_valid = false;
        s_observer.last_learning_flags = record->learning_flags;
        return;
    }

    response_x1e9 = ((int64_t)record->improvement_mv * 1000000000LL) /
                    record->charge.q_mA_us;

    if (!s_observer.initialized) {
        s_observer.q_ema_mA_us = record->charge.q_mA_us;
        s_observer.improvement_ema_mv = record->improvement_mv;
        s_observer.response_ema_x1e9 = response_x1e9;
        s_observer.response_min_x1e9 = clamp_i32(response_x1e9);
        s_observer.response_max_x1e9 = clamp_i32(response_x1e9);
        s_observer.initialized = true;
    } else {
        s_observer.q_ema_mA_us = ema_i64(
            s_observer.q_ema_mA_us,
            record->charge.q_mA_us,
            BLC_V41_Q_ALPHA_PERMILLE);
        s_observer.improvement_ema_mv = (int32_t)ema_i64(
            s_observer.improvement_ema_mv,
            record->improvement_mv,
            BLC_V41_IMPROVEMENT_ALPHA_PERMILLE);
        s_observer.response_ema_x1e9 = ema_i64(
            s_observer.response_ema_x1e9,
            response_x1e9,
            BLC_V41_RESPONSE_ALPHA_PERMILLE);
        if (response_x1e9 < s_observer.response_min_x1e9) {
            s_observer.response_min_x1e9 = clamp_i32(response_x1e9);
        }
        if (response_x1e9 > s_observer.response_max_x1e9) {
            s_observer.response_max_x1e9 = clamp_i32(response_x1e9);
        }
    }

    s_observer.valid_count++;
    s_observer.last_pulse_id = record->pulse_id;
    s_observer.last_learning_flags = BLC_V4_FLAG_NONE;
    s_observer.quality_valid = true;
}

const BLC_V41_Observer_t *BLC_V41_GetStatus(void)
{
    return &s_observer;
}
