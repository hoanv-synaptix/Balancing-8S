#ifndef PWM_STATUS_H
#define PWM_STATUS_H

typedef enum {
    PWM_OK = 0,
    PWM_ERR_ARGUMENT,
    PWM_ERR_NOT_INITIALIZED,
    PWM_ERR_NOT_CONFIGURED,
    PWM_ERR_FREQUENCY,
    PWM_ERR_DUTY,
    PWM_ERR_TIMER_CLOCK,
    PWM_ERR_GAP,
    PWM_ERR_HAL
} pwm_status_t;

#endif
