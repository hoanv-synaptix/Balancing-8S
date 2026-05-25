#include "phase_pwm_calc.h"

#include <stddef.h>
#include <string.h>

#define PHASE_PWM_TIMER_MAX_PERIOD_TICKS 65536u
#define PHASE_PWM_NS_PER_MS 1000000u
#define PHASE_PWM_HZ_PER_KHZ 1000u

static uint32_t ceil_div_u32(uint32_t numerator, uint32_t denominator) {
    if (denominator == 0u) {
        return 0u;
    }

    return (uint32_t)((numerator + denominator - 1u) / denominator);
}

phase_pwm_status_t phase_pwm_calc(uint32_t timer_clock_hz,
                                  uint32_t frequency_hz,
                                  uint8_t duty_percent,
                                  uint32_t minimum_gap_ns,
                                  phase_pwm_calc_result_t *result) {
    if (result == NULL) {
        return PHASE_PWM_ERR_ARGUMENT;
    }

    memset(result, 0, sizeof(*result));

    if ((frequency_hz < PHASE_PWM_MIN_FREQUENCY_HZ) ||
        (frequency_hz > PHASE_PWM_MAX_FREQUENCY_HZ)) {
        return PHASE_PWM_ERR_FREQUENCY;
    }

    if (duty_percent > PHASE_PWM_MAX_DUTY_PERCENT) {
        return PHASE_PWM_ERR_DUTY;
    }

    const uint32_t center_aligned_denominator = 2u * frequency_hz;
    const uint32_t period_ticks =
        (timer_clock_hz + frequency_hz) / center_aligned_denominator;

    if ((period_ticks < 2u) || (period_ticks > PHASE_PWM_TIMER_MAX_PERIOD_TICKS)) {
        return PHASE_PWM_ERR_TIMER_CLOCK;
    }

    const uint32_t timer_clock_khz =
        ceil_div_u32(timer_clock_hz, PHASE_PWM_HZ_PER_KHZ);
    if ((timer_clock_khz != 0u) &&
        (minimum_gap_ns > (UINT32_MAX / timer_clock_khz))) {
        return PHASE_PWM_ERR_GAP;
    }

    const uint32_t deadtime_ticks =
        ceil_div_u32(minimum_gap_ns * timer_clock_khz, PHASE_PWM_NS_PER_MS);

    if (deadtime_ticks >= period_ticks) {
        return PHASE_PWM_ERR_GAP;
    }

    const uint32_t requested_pulse_ticks =
        ((uint32_t)duty_percent * period_ticks) / 100u;
    const uint32_t max_pulse_ticks = (period_ticks - deadtime_ticks) / 2u;
    uint32_t pulse_ticks = requested_pulse_ticks;
    bool duty_clamped = false;

    if (pulse_ticks > max_pulse_ticks) {
        pulse_ticks = max_pulse_ticks;
        duty_clamped = true;
    }

    result->prescaler = 0u;
    result->arr = period_ticks; // Center-aligned mode period is 2*ARR, no need to subtract 1
    result->ccr_ch1 = pulse_ticks;
    result->ccr_ch4 = period_ticks - pulse_ticks;
    result->deadtime_ticks = deadtime_ticks;
    result->pulse_ticks = pulse_ticks;
    result->gap_ticks = period_ticks - (2u * pulse_ticks);
    result->actual_duty_x100 = (pulse_ticks * 10000u) / period_ticks;
    result->duty_clamped = duty_clamped;
    result->outputs_enabled = (pulse_ticks > 0u);

    return PHASE_PWM_OK;
}
