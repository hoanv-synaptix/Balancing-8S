#include "blc_ntc.h"

#include "adc.h"
#include "bms_data.h"
#include "logger.h"
#include "main.h"

#include <math.h>
#include <stddef.h>

typedef enum {
    BLC_NTC_IDLE = 0,
    BLC_NTC_MUX_OFF_WAIT,
    BLC_NTC_MUX_SETTLE,
    BLC_NTC_SAMPLE
} BLC_NtcState_t;

static BLC_NtcConfig_t s_config;
static BLC_NtcRecord_t s_records[BLC_NTC_CELL_COUNT];
static BLC_NtcState_t s_state;
static uint8_t s_cell;
static uint32_t s_deadline_ms;
static uint32_t s_scan_generation;
static uint32_t s_scan_interval_ms;
static uint16_t s_samples[BLC_NTC_SAMPLE_COUNT];
static uint8_t s_sample_count;

static bool due(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static uint16_t median_u16(const uint16_t values[BLC_NTC_SAMPLE_COUNT])
{
    uint16_t sorted[BLC_NTC_SAMPLE_COUNT];
    for (uint8_t i = 0U; i < BLC_NTC_SAMPLE_COUNT; ++i) sorted[i] = values[i];
    for (uint8_t i = 1U; i < BLC_NTC_SAMPLE_COUNT; ++i) {
        uint16_t value = sorted[i]; uint8_t j = i;
        while (j > 0U && sorted[j - 1U] > value) { sorted[j] = sorted[j - 1U]; --j; }
        sorted[j] = value;
    }
    if ((BLC_NTC_SAMPLE_COUNT % 2U) != 0U) {
        return sorted[BLC_NTC_SAMPLE_COUNT / 2U];
    }
    return (uint16_t)(((uint32_t)sorted[(BLC_NTC_SAMPLE_COUNT / 2U) - 1U] +
                       (uint32_t)sorted[BLC_NTC_SAMPLE_COUNT / 2U] + 1U) / 2U);
}

static void mux_disable(void)
{
    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_SET);
}

static void mux_select(uint8_t cell)
{
    const uint8_t y = cell - 1U;
    mux_disable();
    HAL_GPIO_WritePin(ANSW_A_IO_GPIO_Port, ANSW_A_IO_Pin,
                      (y & 1U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_B_IO_GPIO_Port, ANSW_B_IO_Pin,
                      (y & 2U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_C_IO_GPIO_Port, ANSW_C_IO_Pin,
                      (y & 4U) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_RESET);
}

static void update_bms_temperature_summary(void)
{
    bool found = false;
    for (uint8_t i = 0U; i < BLC_NTC_CELL_COUNT; ++i) {
        if (!s_records[i].valid || !s_records[i].filtered_valid) continue;
        g_bms.cell_temp_x10[i] = s_records[i].temperature_filtered_x10;
        if (!found || s_records[i].temperature_filtered_x10 >
                         g_bms.cell_temp_max) {
            g_bms.cell_temp_max = s_records[i].temperature_filtered_x10;
            g_bms.cell_temp_max_idx = i;
            found = true;
        }
    }
}

void BLC_Ntc_Init(void)
{
    s_config = (BLC_NtcConfig_t){ BLC_NTC_R25_DEFAULT_OHM, BLC_NTC_BETA_DEFAULT, true };
    for (uint8_t i = 0U; i < BLC_NTC_CELL_COUNT; ++i) s_records[i] = (BLC_NtcRecord_t){0};
    s_state = BLC_NTC_IDLE; s_cell = 1U; s_deadline_ms = HAL_GetTick();
    s_scan_generation = 0U;
    s_scan_interval_ms = BLC_NTC_DEFAULT_SCAN_INTERVAL_MS;
    s_sample_count = 0U;
    for (uint8_t i = 0U; i < BLC_NTC_SAMPLE_COUNT; ++i) s_samples[i] = 0U;
    mux_disable();
}

void BLC_Ntc_SetScanIntervalMs(uint32_t interval_ms)
{
    if (interval_ms != 0U) {
        s_scan_interval_ms = interval_ms;
    }
}

bool BLC_Ntc_SetConfig(uint32_t r25_ohm, uint32_t beta)
{
    if (r25_ohm < BLC_NTC_R25_MIN_OHM || r25_ohm > BLC_NTC_R25_MAX_OHM ||
        beta < BLC_NTC_BETA_MIN || beta > BLC_NTC_BETA_MAX) return false;
    s_config.r25_ohm = r25_ohm; s_config.beta = beta; s_config.provisional = false;
    return true;
}

const BLC_NtcConfig_t *BLC_Ntc_GetConfig(void) { return &s_config; }
uint32_t BLC_Ntc_GetScanGeneration(void) { return s_scan_generation; }
const BLC_NtcRecord_t *BLC_Ntc_GetRecord(uint8_t cell)
{
    return (cell >= 1U && cell <= BLC_NTC_CELL_COUNT) ? &s_records[cell - 1U] : NULL;
}

bool BLC_Ntc_RequestFullScan(void)
{
    if (s_state != BLC_NTC_IDLE) return false;
    s_cell = 1U; s_deadline_ms = HAL_GetTick(); return true;
}

void BLC_Ntc_Evaluate(uint8_t cell, const uint16_t raw_samples[BLC_NTC_SAMPLE_COUNT],
                      uint32_t timestamp_ms, uint32_t flags)
{
    BLC_NtcRecord_t *record;
    uint16_t low; uint16_t high; uint16_t raw;
    if (cell < 1U || cell > BLC_NTC_CELL_COUNT || raw_samples == NULL) return;
    record = &s_records[cell - 1U]; raw = median_u16(raw_samples); low = raw_samples[0]; high = low;
    for (uint8_t i = 0U; i < BLC_NTC_SAMPLE_COUNT; ++i) { if (raw_samples[i] < low) low = raw_samples[i]; if (raw_samples[i] > high) high = raw_samples[i]; }
    if (raw <= BLC_NTC_RAW_LOW_RAIL) flags |= BLC_NTC_FLAG_RAW_LOW_SHORT;
    if (raw >= BLC_NTC_RAW_HIGH_RAIL) flags |= BLC_NTC_FLAG_RAW_HIGH_OPEN;
    if (s_config.provisional) flags |= BLC_NTC_FLAG_PROFILE_PROVISIONAL;
    if (flags != BLC_NTC_FLAG_NONE && flags != BLC_NTC_FLAG_PROFILE_PROVISIONAL) {
        record->valid = false; record->flags = flags; record->timestamp_ms = timestamp_ms; return;
    }
    record->raw = raw; record->sample_span_raw = (uint16_t)(high - low);
    record->resistance_ohm = (uint32_t)(((uint64_t)BLC_NTC_PULLUP_OHM * raw) / (4095U - raw));
    {
        const float r = (float)record->resistance_ohm;
        const float tk = 1.0f / ((1.0f / 298.15f) + logf(r / (float)s_config.r25_ohm) / (float)s_config.beta);
        const float tx10 = (tk - 273.15f) * 10.0f;
        record->temperature_x10 = (int16_t)(tx10 >= 0.0f ? tx10 + 0.5f : tx10 - 0.5f);
    }
    if (!record->filtered_valid) {
        record->temperature_filtered_x10 = record->temperature_x10;
        record->filtered_valid = true;
    } else {
        const int32_t delta = (int32_t)record->temperature_x10 -
                              record->temperature_filtered_x10;
        record->temperature_filtered_x10 = (int16_t)
            ((int32_t)record->temperature_filtered_x10 +
             delta / BLC_NTC_DISPLAY_IIR_DIVISOR);
    }
    record->valid = true; record->flags = flags; record->timestamp_ms = timestamp_ms;
    update_bms_temperature_summary();
}

void BLC_Ntc_Process(uint32_t now_ms, bool injected_available)
{
#if BLC_NTC_RUNTIME_LOG_ENABLED
    uint8_t completed_cell = 0U;
#endif
    if (!injected_available) {
        if (s_state != BLC_NTC_IDLE) {
            mux_disable();
            s_state = BLC_NTC_IDLE;
            s_deadline_ms = now_ms;
        }
        return;
    }

    switch (s_state) {
    case BLC_NTC_IDLE:
        if (!due(now_ms, s_deadline_ms)) return;
        mux_disable();
        s_deadline_ms = now_ms + BLC_NTC_MUX_OFF_WAIT_MS;
        s_state = BLC_NTC_MUX_OFF_WAIT;
        return;

    case BLC_NTC_MUX_OFF_WAIT:
        if (!due(now_ms, s_deadline_ms)) return;
        mux_select(s_cell);
        s_deadline_ms = now_ms + BLC_NTC_MUX_SETTLE_MS;
        s_state = BLC_NTC_MUX_SETTLE;
        return;

    case BLC_NTC_MUX_SETTLE:
        if (!due(now_ms, s_deadline_ms)) return;
        s_sample_count = 0U;
        s_deadline_ms = now_ms;
        s_state = BLC_NTC_SAMPLE;
        return;

    case BLC_NTC_SAMPLE:
        if (!due(now_ms, s_deadline_ms)) return;
        if (!ADC_InjectedReadChannel(ADC_CHANNEL_4,
                                     &s_samples[s_sample_count])) {
            mux_disable();
#if BLC_NTC_RUNTIME_LOG_ENABLED
            completed_cell = s_cell;
#endif
            BLC_Ntc_Evaluate(s_cell, s_samples, now_ms,
                             BLC_NTC_FLAG_ADC_ERROR);
            s_state = BLC_NTC_IDLE;
            s_cell = (s_cell < BLC_NTC_CELL_COUNT) ? (uint8_t)(s_cell + 1U) : 1U;
            s_deadline_ms = now_ms;
            break;
        }
        ++s_sample_count;
        if (s_sample_count < BLC_NTC_SAMPLE_COUNT) {
            s_deadline_ms = now_ms + BLC_NTC_SAMPLE_INTERVAL_MS;
            return;
        }

        mux_disable();
#if BLC_NTC_RUNTIME_LOG_ENABLED
        completed_cell = s_cell;
#endif
        BLC_Ntc_Evaluate(s_cell, s_samples, now_ms, BLC_NTC_FLAG_NONE);
        s_state = BLC_NTC_IDLE;
        if (s_cell < BLC_NTC_CELL_COUNT) {
            ++s_cell;
            s_deadline_ms = now_ms;
        } else {
            s_cell = 1U;
            ++s_scan_generation;
            s_deadline_ms = now_ms + s_scan_interval_ms;
        }
        break;
    }
#if BLC_NTC_RUNTIME_LOG_ENABLED
    if (completed_cell != 0U) {
        const BLC_NtcRecord_t *r = BLC_Ntc_GetRecord(completed_cell);
        LOGI("BLCNTC", "cell=%u valid=%u raw=%u r=%luOhm temp=%ld/%ldx0.1C span=%u flags=0x%08lx\r\n",
             (unsigned)completed_cell, r->valid ? 1U : 0U,
             (unsigned)r->raw, (unsigned long)r->resistance_ohm,
             (long)r->temperature_x10,
             (long)r->temperature_filtered_x10,
             (unsigned)r->sample_span_raw, (unsigned long)r->flags);
    }
#endif
}
