#include "phase_pwm.h"
#include "phase_pwm_calc.h"
#include "main.h"

#include <stddef.h>

extern TIM_HandleTypeDef htim1;
static bool phase_pwm_is_configured;
/* STM32 center-aligned PWM period is 2 * ARR timer ticks. */
static uint32_t phase_pwm_half_period_ticks;
static uint32_t phase_pwm_deadtime_ticks;

static uint32_t phase_pwm_get_timer_clock(TIM_HandleTypeDef *htim) {
    RCC_ClkInitTypeDef clock_config;
    uint32_t flash_latency = 0u;

    HAL_RCC_GetClockConfig(&clock_config, &flash_latency);

    uint32_t timer_clock_hz;
    
    bool is_apb2 = (htim->Instance == TIM1);
#if defined(TIM8)
    if (htim->Instance == TIM8) is_apb2 = true;
#endif
#if defined(TIM9)
    if (htim->Instance == TIM9) is_apb2 = true;
#endif
#if defined(TIM10)
    if (htim->Instance == TIM10) is_apb2 = true;
#endif
#if defined(TIM11)
    if (htim->Instance == TIM11) is_apb2 = true;
#endif

    if (is_apb2) {
        timer_clock_hz = HAL_RCC_GetPCLK2Freq();
        if (clock_config.APB2CLKDivider != RCC_HCLK_DIV1) {
            timer_clock_hz *= 2u;
        }
    } else {
        timer_clock_hz = HAL_RCC_GetPCLK1Freq();
        if (clock_config.APB1CLKDivider != RCC_HCLK_DIV1) {
            timer_clock_hz *= 2u;
        }
    }

    return timer_clock_hz;
}

static pwm_status_t phase_pwm_check_handle(TIM_HandleTypeDef *htim) {
    if (htim == NULL) {
        return PWM_ERR_ARGUMENT;
    }

    return PWM_OK;
}

static void phase_pwm_gate_outputs_off(TIM_HandleTypeDef *htim) {
    htim->Instance->BDTR &= ~TIM_BDTR_MOE;
    htim->Instance->CR1 &= ~TIM_CR1_CEN;
    htim->Instance->CCER &= ~(TIM_CCER_CC1E | TIM_CCER_CC4E);
}

static void phase_pwm_gate_outputs_on(TIM_HandleTypeDef *htim) {
    htim->Instance->CCER |= (TIM_CCER_CC1E | TIM_CCER_CC4E);
    htim->Instance->BDTR |= TIM_BDTR_MOE;
    htim->Instance->CR1 |= TIM_CR1_CEN;
}

static pwm_status_t phase_pwm_apply_internal(TIM_HandleTypeDef *htim,
                                              uint32_t frequency_hz,
                                              uint8_t duty_percent,
                                              uint32_t deadtime_ns) {
    pwm_status_t status = phase_pwm_check_handle(htim);
    if (status != PWM_OK) {
        return status;
    }

    phase_pwm_calc_result_t config;
    status = phase_pwm_calc(phase_pwm_get_timer_clock(htim),
                            frequency_hz,
                            duty_percent,
                            deadtime_ns,
                            &config);
    if (status != PWM_OK) {
        return status;
    }

    phase_pwm_gate_outputs_off(htim);
    htim->Instance->CR1 |= TIM_CR1_ARPE;
    __HAL_TIM_ENABLE_OCxPRELOAD(htim, TIM_CHANNEL_1);
    __HAL_TIM_ENABLE_OCxPRELOAD(htim, TIM_CHANNEL_4);
    __HAL_TIM_SET_PRESCALER(htim, config.prescaler);
    __HAL_TIM_SET_AUTORELOAD(htim, config.arr);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_1, config.ccr_ch1);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_4, config.ccr_ch4);

    if (HAL_TIM_GenerateEvent(htim, TIM_EVENTSOURCE_UPDATE) != HAL_OK) {
        return PWM_ERR_HAL;
    }
    __HAL_TIM_SET_COUNTER(htim, 0u);
    phase_pwm_half_period_ticks = config.arr;
    phase_pwm_deadtime_ticks = config.deadtime_ticks;

    return PWM_OK;
}

pwm_status_t phase_pwm_init(void) {
    if (htim1.Instance != TIM1) {
        return PWM_ERR_ARGUMENT;
    }
    phase_pwm_gate_outputs_off(&htim1);
    phase_pwm_is_configured = false;
    phase_pwm_half_period_ticks = 0u;
    phase_pwm_deadtime_ticks = 0u;
    return PWM_OK;
}

pwm_status_t phase_pwm_configure(uint32_t frequency_hz,
                                 uint8_t duty_percent,
                                 uint32_t deadtime_ns) {
    phase_pwm_is_configured = false;
    pwm_status_t status = phase_pwm_apply_internal(
        &htim1, frequency_hz, duty_percent, deadtime_ns);
    if (status == PWM_OK) {
        phase_pwm_is_configured = true;
    }
    return status;
}

pwm_status_t phase_pwm_set_duty(uint8_t duty_percent) {
    if (!phase_pwm_is_configured) {
        return PWM_ERR_NOT_CONFIGURED;
    }
    if (duty_percent > PHASE_PWM_MAX_DUTY_PERCENT) {
        return PWM_ERR_DUTY;
    }

    TIM_HandleTypeDef *htim = &htim1;
    uint32_t pulse_ticks = 0u;
    const uint32_t half_period_ticks = phase_pwm_half_period_ticks;

    if (half_period_ticks == 0u) {
        return PWM_ERR_NOT_CONFIGURED;
    }

    if (duty_percent > 0u) {
        const uint32_t requested_pulse_ticks =
            ((uint32_t)duty_percent * half_period_ticks + 50u) / 100u;
        const uint32_t max_pulse_ticks =
            (half_period_ticks - phase_pwm_deadtime_ticks) / 2u;

        pulse_ticks = requested_pulse_ticks;
        if (pulse_ticks > max_pulse_ticks) {
            pulse_ticks = max_pulse_ticks;
        }
    }

    /* CCR preload is enabled during configure(). Both values are committed
     * by the next TIM1 update event; do not touch CEN, CCER or MOE here. */
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_1, pulse_ticks);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_4,
                          (pulse_ticks == 0u) ? (half_period_ticks + 1u)
                                              : (half_period_ticks - pulse_ticks));

    return PWM_OK;
}

pwm_status_t phase_pwm_start(void) {
    if (!phase_pwm_is_configured) {
        return PWM_ERR_NOT_CONFIGURED;
    }

    phase_pwm_gate_outputs_on(&htim1);

    return PWM_OK;
}

pwm_status_t phase_pwm_stop(void) {
    TIM_HandleTypeDef *htim = &htim1;
    pwm_status_t status = phase_pwm_check_handle(htim);
    if (status != PWM_OK) {
        return status;
    }

    phase_pwm_gate_outputs_off(htim);

    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_1, 0u);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_4,
                          __HAL_TIM_GET_AUTORELOAD(htim) + 1u);

    return PWM_OK;
}
