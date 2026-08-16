#include "board_ntc.h"

#include "adc.h"
#include "dcdc_power.h"

#include <math.h>
#include <stddef.h>

static board_ntc_status_t s_status;
static uint32_t s_next_sample_ms;

static bool due(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static uint16_t median_u16(const uint16_t values[BOARD_NTC_SAMPLE_COUNT])
{
    uint16_t sorted[BOARD_NTC_SAMPLE_COUNT];

    for (uint8_t i = 0U; i < BOARD_NTC_SAMPLE_COUNT; ++i) {
        sorted[i] = values[i];
    }
    for (uint8_t i = 1U; i < BOARD_NTC_SAMPLE_COUNT; ++i) {
        const uint16_t value = sorted[i];
        uint8_t j = i;
        while (j > 0U && sorted[j - 1U] > value) {
            sorted[j] = sorted[j - 1U];
            --j;
        }
        sorted[j] = value;
    }
    return sorted[BOARD_NTC_SAMPLE_COUNT / 2U];
}

static void trip_protection(void)
{
    if (s_status.protection_tripped) {
        return;
    }
    s_status.protection_tripped = true;
    DCDC_PowerForceSafe();
}

static void evaluate_samples(const uint16_t samples[BOARD_NTC_SAMPLE_COUNT],
                             uint32_t timestamp_ms, uint32_t flags)
{
    const uint16_t raw = median_u16(samples);
    s_status.raw = raw;
    s_status.timestamp_ms = timestamp_ms;

    if (raw <= BOARD_NTC_RAW_LOW_RAIL) {
        flags |= BOARD_NTC_FLAG_RAW_LOW_SHORT;
    }
    if (raw >= BOARD_NTC_RAW_HIGH_RAIL) {
        flags |= BOARD_NTC_FLAG_RAW_HIGH_OPEN;
    }

    if (flags != BOARD_NTC_FLAG_NONE) {
        s_status.valid = false;
        s_status.flags = flags;
        trip_protection();
        return;
    }

    s_status.resistance_ohm = (uint32_t)(((uint64_t)BOARD_NTC_PULLUP_OHM * raw) /
                                         (4095U - raw));
    {
        const float resistance = (float)s_status.resistance_ohm;
        const float temperature_kelvin = 1.0f /
            ((1.0f / 298.15f) +
             (logf(resistance / (float)BOARD_NTC_R25_OHM) /
              (float)BOARD_NTC_BETA));
        const float temperature_x10 = (temperature_kelvin - 273.15f) * 10.0f;
        s_status.temperature_x10 = (int16_t)(temperature_x10 >= 0.0f
            ? temperature_x10 + 0.5f : temperature_x10 - 0.5f);
    }
    s_status.valid = true;
    s_status.flags = BOARD_NTC_FLAG_NONE;

    if (s_status.temperature_x10 >= s_status.max_temperature_x10) {
        trip_protection();
    }
}

void board_ntc_init(void)
{
    s_status = (board_ntc_status_t){0};
    s_status.max_temperature_x10 = BOARD_NTC_DEFAULT_MAX_TEMP_X10;
    s_next_sample_ms = HAL_GetTick() + BOARD_NTC_STARTUP_DELAY_MS;
}

void board_ntc_process(uint32_t now_ms)
{
    uint16_t samples[BOARD_NTC_SAMPLE_COUNT] = {0};
    uint32_t flags = BOARD_NTC_FLAG_NONE;

    if (!due(now_ms, s_next_sample_ms)) {
        return;
    }
    s_next_sample_ms = now_ms + BOARD_NTC_SAMPLE_INTERVAL_MS;

    for (uint8_t i = 0U; i < BOARD_NTC_SAMPLE_COUNT; ++i) {
        if (!ADC_InjectedReadChannel(ADC_CHANNEL_5, &samples[i])) {
            flags |= BOARD_NTC_FLAG_ADC_ERROR;
            break;
        }
    }
    evaluate_samples(samples, now_ms, flags);
}

bool board_ntc_set_max_temperature_x10(uint32_t temperature_x10)
{
    if (temperature_x10 <= BOARD_NTC_MIN_MAX_TEMP_X10 ||
        temperature_x10 > BOARD_NTC_MAX_MAX_TEMP_X10) {
        return false;
    }
    s_status.max_temperature_x10 = (int16_t)temperature_x10;
    return true;
}

bool board_ntc_get_status(board_ntc_status_t *status)
{
    if (status == NULL) {
        return false;
    }
    *status = s_status;
    return true;
}
