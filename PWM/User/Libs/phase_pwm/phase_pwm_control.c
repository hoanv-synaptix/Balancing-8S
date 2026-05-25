#include "phase_pwm_control.h"

#include <stddef.h>
#include <string.h>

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

static phase_pwm_status_t phase_pwm_check_handle(TIM_HandleTypeDef *htim) {
    if (htim == NULL) {
        return PHASE_PWM_ERR_ARGUMENT;
    }

    return PHASE_PWM_OK;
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

phase_pwm_status_t phase_pwm_apply(TIM_HandleTypeDef *htim,
                                   uint32_t frequency_hz,
                                   uint8_t duty_percent,
                                   uint32_t deadtime_ns,
                                   phase_pwm_calc_result_t *applied) {
    phase_pwm_status_t status = phase_pwm_check_handle(htim);
    if (status != PHASE_PWM_OK) {
        return status;
    }

    phase_pwm_calc_result_t config;
    status = phase_pwm_calc(phase_pwm_get_timer_clock(htim),
                            frequency_hz,
                            duty_percent,
                            deadtime_ns,
                            &config);
    if (status != PHASE_PWM_OK) {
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
        return PHASE_PWM_ERR_HAL;
    }
    __HAL_TIM_SET_COUNTER(htim, 0u);

    if (applied != NULL) {
        memcpy(applied, &config, sizeof(config));
    }

    return PHASE_PWM_OK;
}

phase_pwm_status_t phase_pwm_start(TIM_HandleTypeDef *htim,
                                   uint32_t frequency_hz,
                                   uint8_t duty_percent,
                                   uint32_t deadtime_ns,
                                   phase_pwm_calc_result_t *applied) {
    phase_pwm_calc_result_t local_applied;
    phase_pwm_calc_result_t *target =
        (applied != NULL) ? applied : &local_applied;
    phase_pwm_status_t status =
        phase_pwm_apply(htim, frequency_hz, duty_percent, deadtime_ns, target);
    if (status != PHASE_PWM_OK) {
        return status;
    }

    if (target->outputs_enabled) {
        phase_pwm_gate_outputs_on(htim);
    }

    return PHASE_PWM_OK;
}

phase_pwm_status_t phase_pwm_stop(TIM_HandleTypeDef *htim) {
    phase_pwm_status_t status = phase_pwm_check_handle(htim);
    if (status != PHASE_PWM_OK) {
        return status;
    }

    phase_pwm_gate_outputs_off(htim);

    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_1, 0u);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_4,
                          __HAL_TIM_GET_AUTORELOAD(htim) + 1u);

    return PHASE_PWM_OK;
}
