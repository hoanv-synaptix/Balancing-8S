#include "chg_pump.h"
#include "main.h"
#include <stdbool.h>

extern TIM_HandleTypeDef htim4;

#define CHG_PUMP_TIMER_MAX_HZ 200000U

static bool chg_pump_initialized;
static bool chg_pump_configured;

static uint32_t chg_pump_tim4_clock_hz(void) {
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
    uint32_t ppre1 = READ_BIT(RCC->CFGR, RCC_CFGR_PPRE1);

    return (ppre1 == RCC_HCLK_DIV1) ? pclk1 : (pclk1 * 2U);
}

pwm_status_t chg_pump_init(void) {
    if (htim4.Instance != TIM4) {
        return PWM_ERR_ARGUMENT;
    }

    HAL_TIM_PWM_Stop(&htim4, TIM_CHANNEL_2);
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_2, 0U);
    chg_pump_initialized = true;
    chg_pump_configured = false;
    return PWM_OK;
}

pwm_status_t chg_pump_configure(uint32_t frequency_hz, uint8_t duty_percent) {
    if (!chg_pump_initialized) return PWM_ERR_NOT_INITIALIZED;
    if (frequency_hz < 1000 || frequency_hz > CHG_PUMP_TIMER_MAX_HZ) return PWM_ERR_FREQUENCY;
    if (duty_percent > 100) return PWM_ERR_DUTY;

    uint32_t timer_clk = chg_pump_tim4_clock_hz();
    uint32_t period_counts = timer_clk / frequency_hz;
    if (period_counts == 0U || period_counts > 0x10000U) return PWM_ERR_FREQUENCY;

    uint32_t period = period_counts - 1U;
    uint32_t pulse = period_counts * duty_percent / 100U;

    htim4.Init.Prescaler = 0U;
    htim4.Init.Period = period;
    TIM4->PSC = 0U;
    TIM4->ARR = period;
    TIM4->CCR2 = pulse;
    TIM4->EGR = TIM_EGR_UG;

    chg_pump_configured = true;
    return PWM_OK;
}

pwm_status_t chg_pump_start(void) {
    if (!chg_pump_initialized) return PWM_ERR_NOT_INITIALIZED;
    if (!chg_pump_configured) return PWM_ERR_NOT_CONFIGURED;
    if (HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_2) != HAL_OK) {
        return PWM_ERR_HAL;
    }
    return PWM_OK;
}

pwm_status_t chg_pump_stop(void) {
    if (!chg_pump_initialized) return PWM_ERR_NOT_INITIALIZED;
    if (HAL_TIM_PWM_Stop(&htim4, TIM_CHANNEL_2) != HAL_OK) {
        return PWM_ERR_HAL;
    }
    /* Force output LOW by setting pulse to 0 */
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_2, 0);
    return PWM_OK;
}
