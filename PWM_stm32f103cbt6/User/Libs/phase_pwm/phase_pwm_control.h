#ifndef PHASE_PWM_CONTROL_H
#define PHASE_PWM_CONTROL_H

#include "phase_pwm_calc.h"
#include "stm32f1xx_hal.h"

#ifndef PHASE_PWM_BOOT_ENABLE
#define PHASE_PWM_BOOT_ENABLE 0
#endif

#define PHASE_PWM_DEFAULT_FREQUENCY_HZ 100000u
#define PHASE_PWM_DEFAULT_DUTY_PERCENT 30u

phase_pwm_status_t phase_pwm_apply(TIM_HandleTypeDef *htim,
                                   uint32_t frequency_hz,
                                   uint8_t duty_percent,
                                   uint32_t deadtime_ns,
                                   phase_pwm_calc_result_t *applied);

phase_pwm_status_t phase_pwm_start(TIM_HandleTypeDef *htim,
                                   uint32_t frequency_hz,
                                   uint8_t duty_percent,
                                   uint32_t deadtime_ns,
                                   phase_pwm_calc_result_t *applied);

phase_pwm_status_t phase_pwm_stop(TIM_HandleTypeDef *htim);

#endif
