#include "phase_pwm_calc.h"

#include <stddef.h>
#include <string.h>

#define PHASE_PWM_TIMER_MAX_HALF_PERIOD_TICKS 65535u
#define PHASE_PWM_NS_PER_MS 1000000u
#define PHASE_PWM_HZ_PER_KHZ 1000u

/** @brief Calculate unsigned ceiling division without floating point. */
static uint32_t ceil_div_u32(uint32_t numerator, uint32_t denominator) {
    if (denominator == 0u) {
        return 0u;
    }

    return (uint32_t)((numerator + denominator - 1u) / denominator);
}

/** @brief Calculate center-aligned TIM1 timing from duty in permille. */
pwm_status_t phase_pwm_calc_permille(uint32_t timer_clock_hz,
                                     uint32_t frequency_hz,
                                     uint16_t duty_permille,
                                     uint32_t minimum_gap_ns,
                                     phase_pwm_calc_result_t *result) {
    if (result == NULL) {
        return PWM_ERR_ARGUMENT;
    }

    memset(result, 0, sizeof(*result));

    if ((frequency_hz < PHASE_PWM_MIN_FREQUENCY_HZ) ||
        (frequency_hz > PHASE_PWM_MAX_FREQUENCY_HZ)) {
        return PWM_ERR_FREQUENCY;
    }

    if (duty_permille > PHASE_PWM_MAX_DUTY_PERMILLE) {
        return PWM_ERR_DUTY;
    }

    const uint32_t center_aligned_denominator = 2u * frequency_hz;
    const uint32_t half_period_ticks =
        (timer_clock_hz + frequency_hz) / center_aligned_denominator;

    if ((half_period_ticks < 2u) ||
        (half_period_ticks > PHASE_PWM_TIMER_MAX_HALF_PERIOD_TICKS)) {
        return PWM_ERR_TIMER_CLOCK;
    }

    const uint32_t timer_clock_khz =
        ceil_div_u32(timer_clock_hz, PHASE_PWM_HZ_PER_KHZ);
    if ((timer_clock_khz != 0u) &&
        (minimum_gap_ns > (UINT32_MAX / timer_clock_khz))) {
        return PWM_ERR_GAP;
    }

    const uint32_t deadtime_ticks =
        ceil_div_u32(minimum_gap_ns * timer_clock_khz, PHASE_PWM_NS_PER_MS);

    if (deadtime_ticks >= half_period_ticks) {
        return PWM_ERR_GAP;
    }

    const uint32_t requested_pulse_ticks =
        ((uint32_t)duty_permille * half_period_ticks + 500u) / 1000u;
    const uint32_t max_pulse_ticks = (half_period_ticks - deadtime_ticks) / 2u;
    uint32_t pulse_ticks = requested_pulse_ticks;
    bool duty_clamped = false;

    if (pulse_ticks > max_pulse_ticks) {
        pulse_ticks = max_pulse_ticks;
        duty_clamped = true;
    }

    result->prescaler = 0u;
    /* STM32 center-aligned PWM period is 2 * ARR timer ticks. */
    result->arr = half_period_ticks;
    result->ccr_ch1 = pulse_ticks;
    /* CH4 uses PWM mode 2. ARR - CCR4 gives the same pulse width as CH1. */
    result->ccr_ch4 = half_period_ticks - pulse_ticks;
    result->deadtime_ticks = deadtime_ticks;
    result->pulse_ticks = pulse_ticks;
    result->gap_ticks = half_period_ticks - (2u * pulse_ticks);
    result->actual_duty_x100 = (pulse_ticks * 10000u) / half_period_ticks;
    result->duty_clamped = duty_clamped;
    result->outputs_enabled = (pulse_ticks > 0u);

    return PWM_OK;
}

/** @brief Compatibility wrapper accepting duty in whole percent. */
pwm_status_t phase_pwm_calc(uint32_t timer_clock_hz,
                            uint32_t frequency_hz,
                            uint8_t duty_percent,
                            uint32_t minimum_gap_ns,
                            phase_pwm_calc_result_t *result)
{
    const uint16_t duty_permille = (uint16_t)duty_percent * 10u;
    return phase_pwm_calc_permille(timer_clock_hz,
                                   frequency_hz,
                                   duty_permille,
                                   minimum_gap_ns,
                                   result);
}
