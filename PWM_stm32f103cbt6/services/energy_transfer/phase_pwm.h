#ifndef PHASE_PWM_H
#define PHASE_PWM_H

#include <stdint.h>
#include "pwm_status.h"

/* TIM1 CH1/CH4: PA8/PA11. The timer handle stays private to the library. */
pwm_status_t phase_pwm_init(void);

pwm_status_t phase_pwm_configure(uint32_t frequency_hz,
                                 uint8_t duty_percent,
                                 uint32_t deadtime_ns);

pwm_status_t phase_pwm_set_duty(uint8_t duty_percent);

pwm_status_t phase_pwm_set_duty_permille(uint16_t duty_permille);
pwm_status_t phase_pwm_set_duty_permille_fast(uint16_t duty_permille);

pwm_status_t phase_pwm_start(void);

pwm_status_t phase_pwm_stop(void);

#endif
