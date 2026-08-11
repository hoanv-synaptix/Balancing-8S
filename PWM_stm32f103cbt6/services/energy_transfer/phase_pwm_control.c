#include "phase_pwm.h"
#include "phase_pwm_calc.h"
#include "main.h"
#include "dcdc_config.h"

#include <stddef.h>

extern TIM_HandleTypeDef htim1;
static bool phase_pwm_is_configured;
/* STM32 center-aligned PWM period is 2 * ARR timer ticks. */
static uint32_t phase_pwm_half_period_ticks;
static uint32_t phase_pwm_deadtime_ticks;
static uint32_t phase_pwm_fast_ticks_per_permille_q16;

#define PHASE_PWM_PIN_MASK ((uint16_t)(PWMA_TIM1_Pin | GPIO_PIN_11))

static void phase_pwm_set_pins_safe(void) {
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOA, PHASE_PWM_PIN_MASK, GPIO_PIN_RESET);
    gpio.Pin = PHASE_PWM_PIN_MASK;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &gpio);
    HAL_GPIO_WritePin(GPIOA, PHASE_PWM_PIN_MASK, GPIO_PIN_RESET);
}

static void phase_pwm_set_pins_af(void) {
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    gpio.Pin = PHASE_PWM_PIN_MASK;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &gpio);
}

/** @brief Resolve the effective timer clock including APB timer doubling. */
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

/** @brief Validate a timer handle before register access. */
static pwm_status_t phase_pwm_check_handle(TIM_HandleTypeDef *htim) {
    if (htim == NULL) {
        return PWM_ERR_ARGUMENT;
    }

    return PWM_OK;
}

/** @brief Disable TIM1 outputs without changing the configured frequency. */
static void phase_pwm_gate_outputs_off(TIM_HandleTypeDef *htim) {
    htim->Instance->BDTR &= ~TIM_BDTR_MOE;
    htim->Instance->CR1 &= ~TIM_CR1_CEN;
    htim->Instance->CCER &= ~(TIM_CCER_CC1E | TIM_CCER_CC3E | TIM_CCER_CC4E);
}

/** @brief Enable the already configured TIM1 PWM outputs. */
static void phase_pwm_gate_outputs_on(TIM_HandleTypeDef *htim) {
    htim->Instance->CCER |= (TIM_CCER_CC1E | TIM_CCER_CC3E | TIM_CCER_CC4E);
    htim->Instance->BDTR |= TIM_BDTR_MOE;
    htim->Instance->CR1 |= TIM_CR1_CEN;
}

void phase_pwm_force_safe(void) {
    TIM1->BDTR &= ~TIM_BDTR_MOE;
    TIM1->CCER &= ~(TIM_CCER_CC1E | TIM_CCER_CC3E | TIM_CCER_CC4E);
    TIM1->CR1 &= ~TIM_CR1_CEN;
    TIM1->CCR1 = 0u;
    TIM1->CCR4 = 0u;
    phase_pwm_set_pins_safe();
}

bool phase_pwm_is_output_enabled(void) {
    const uint32_t active = TIM1->BDTR & TIM_BDTR_MOE;
    const uint32_t channels = TIM1->CCER &
        (TIM_CCER_CC1E | TIM_CCER_CC4E);
    return (active != 0u) && (channels != 0u) &&
           ((TIM1->CR1 & TIM_CR1_CEN) != 0u);
}

/** @brief Apply frequency, gap, phase and initial duty to a timer. */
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
    htim->Instance->CCMR2 = (htim->Instance->CCMR2 & ~TIM_CCMR2_OC3M) |
                            (6U << TIM_CCMR2_OC3M_Pos);
    __HAL_TIM_ENABLE_OCxPRELOAD(htim, TIM_CHANNEL_1);
    __HAL_TIM_ENABLE_OCxPRELOAD(htim, TIM_CHANNEL_3);
    __HAL_TIM_ENABLE_OCxPRELOAD(htim, TIM_CHANNEL_4);
    __HAL_TIM_SET_PRESCALER(htim, config.prescaler);
    __HAL_TIM_SET_AUTORELOAD(htim, config.arr);
    /* TIM1 update/TRGO is the 10 kHz timing root for DCDC feedback. In
     * center-aligned mode there are two counter end-points per PWM period. */
    htim->Instance->RCR = DCDC_TIM1_REPETITION_COUNTER;
    htim->Instance->CR2 = (htim->Instance->CR2 & ~TIM_CR2_MMS) |
                          TIM_TRGO_UPDATE;
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_1, config.ccr_ch1);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_3, config.arr / 2U);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_4, config.ccr_ch4);

    if (HAL_TIM_GenerateEvent(htim, TIM_EVENTSOURCE_UPDATE) != HAL_OK) {
        return PWM_ERR_HAL;
    }
    __HAL_TIM_SET_COUNTER(htim, 0u);
    phase_pwm_half_period_ticks = config.arr;
    phase_pwm_deadtime_ticks = config.deadtime_ticks;
    phase_pwm_fast_ticks_per_permille_q16 =
        (phase_pwm_half_period_ticks * 65536UL) /
        1000UL;

    return PWM_OK;
}

/** @brief Initialize the PWM owner in an output-disabled state. */
pwm_status_t phase_pwm_init(void) {
    if (htim1.Instance != TIM1) {
        return PWM_ERR_ARGUMENT;
    }
    phase_pwm_force_safe();
    phase_pwm_is_configured = false;
    phase_pwm_half_period_ticks = 0u;
    phase_pwm_deadtime_ticks = 0u;
    phase_pwm_fast_ticks_per_permille_q16 = 0u;
    return PWM_OK;
}

/** @brief Configure center-aligned PWM frequency, duty and minimum gap. */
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

/** @brief Update preloaded PWM duty without starting or stopping TIM1. */
pwm_status_t phase_pwm_set_duty_permille(uint16_t duty_permille) {
    if (!phase_pwm_is_configured) {
        return PWM_ERR_NOT_CONFIGURED;
    }
    if (duty_permille > PHASE_PWM_MAX_DUTY_PERMILLE) {
        return PWM_ERR_DUTY;
    }

    TIM_HandleTypeDef *htim = &htim1;
    uint32_t pulse_ticks = 0u;
    const uint32_t half_period_ticks = phase_pwm_half_period_ticks;

    if (half_period_ticks == 0u) {
        return PWM_ERR_NOT_CONFIGURED;
    }

    if (duty_permille > 0u) {
        const uint32_t requested_pulse_ticks =
            ((uint32_t)duty_permille * half_period_ticks + 500u) / 1000u;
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

/** @brief Update CCR preload using precomputed arithmetic for fast ISR use. */
pwm_status_t phase_pwm_set_duty_permille_fast(uint16_t duty_permille)
{
    if (!phase_pwm_is_configured || phase_pwm_half_period_ticks == 0U) {
        return PWM_ERR_NOT_CONFIGURED;
    }
    if (duty_permille > PHASE_PWM_MAX_DUTY_PERMILLE) {
        duty_permille = PHASE_PWM_MAX_DUTY_PERMILLE;
    }

    uint32_t pulse_ticks =
        ((uint32_t)duty_permille * phase_pwm_fast_ticks_per_permille_q16) >> 16;
    const uint32_t max_pulse_ticks =
        (phase_pwm_half_period_ticks - phase_pwm_deadtime_ticks) / 2U;
    if (pulse_ticks > max_pulse_ticks) {
        pulse_ticks = max_pulse_ticks;
    }

    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, pulse_ticks);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_4,
                          (pulse_ticks == 0U) ? (phase_pwm_half_period_ticks + 1U)
                                              : (phase_pwm_half_period_ticks - pulse_ticks));
    return PWM_OK;
}

/** @brief Compatibility wrapper accepting duty in whole percent. */
pwm_status_t phase_pwm_set_duty(uint8_t duty_percent) {
    return phase_pwm_set_duty_permille((uint16_t)duty_percent * 10u);
}

/** @brief Enable TIM1 outputs using the last configured duty. */
pwm_status_t phase_pwm_start(void) {
    if (!phase_pwm_is_configured) {
        return PWM_ERR_NOT_CONFIGURED;
    }

    phase_pwm_gate_outputs_off(&htim1);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, 0u);
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_4,
                          __HAL_TIM_GET_AUTORELOAD(&htim1) + 1u);
    if (HAL_TIM_GenerateEvent(&htim1, TIM_EVENTSOURCE_UPDATE) != HAL_OK) {
        phase_pwm_force_safe();
        return PWM_ERR_HAL;
    }
    __HAL_TIM_SET_COUNTER(&htim1, 0u);
    phase_pwm_set_pins_af();
    phase_pwm_gate_outputs_on(&htim1);

    return PWM_OK;
}

/** @brief Disable TIM1 outputs and preload both channels to zero power. */
pwm_status_t phase_pwm_stop(void) {
    TIM_HandleTypeDef *htim = &htim1;
    pwm_status_t status = phase_pwm_check_handle(htim);
    if (status != PWM_OK) {
        return status;
    }

    phase_pwm_force_safe();

    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_1, 0u);
    __HAL_TIM_SET_COMPARE(htim, TIM_CHANNEL_4,
                          __HAL_TIM_GET_AUTORELOAD(htim) + 1u);

    phase_pwm_set_pins_safe();

    return PWM_OK;
}
