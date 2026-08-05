#ifndef PHASE_PWM_CALC_H
#define PHASE_PWM_CALC_H

#include <stdbool.h>
#include <stdint.h>
#include "phase_pwm.h"

#define PHASE_PWM_MIN_FREQUENCY_HZ 100u
#define PHASE_PWM_MAX_FREQUENCY_HZ 200000u
#define PHASE_PWM_MAX_DUTY_PERCENT 99u
#define PHASE_PWM_MAX_DUTY_PERMILLE 990u

typedef struct {
    uint32_t prescaler;
    uint32_t arr;
    uint32_t ccr_ch1;
    uint32_t ccr_ch4;
    uint32_t deadtime_ticks;
    uint32_t pulse_ticks;
    uint32_t gap_ticks;
    uint32_t actual_duty_x100;
    bool duty_clamped;
    bool outputs_enabled;
} phase_pwm_calc_result_t;

pwm_status_t phase_pwm_calc(uint32_t timer_clock_hz,
                            uint32_t frequency_hz,
                            uint8_t duty_percent,
                            uint32_t minimum_gap_ns,
                            phase_pwm_calc_result_t *result);

pwm_status_t phase_pwm_calc_permille(uint32_t timer_clock_hz,
                                     uint32_t frequency_hz,
                                     uint16_t duty_permille,
                                     uint32_t minimum_gap_ns,
                                     phase_pwm_calc_result_t *result);

#endif
