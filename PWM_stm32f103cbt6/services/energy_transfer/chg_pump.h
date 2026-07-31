#ifndef CHG_PUMP_H
#define CHG_PUMP_H

#include <stdint.h>
#include "pwm_status.h"

/* TIM4 CH2 (PB7) — charge pump PWM for gate-driver bootstrap.
 * Used to generate +12V gate-drive supply for the DCDC MOSFETs. */

/* Prepare the CubeMX-initialized TIM4 CH2 output. Default OFF. */
pwm_status_t chg_pump_init(void);

/* Configure frequency (Hz) and duty cycle (0-100%).
 * Frequency range: 1kHz - 200kHz. */
pwm_status_t chg_pump_configure(uint32_t frequency_hz, uint8_t duty_percent);

/* Start PWM output (CC2E enabled, MOE for advanced timers only). */
pwm_status_t chg_pump_start(void);

/* Stop PWM output (CC2E cleared, output idle LOW). */
pwm_status_t chg_pump_stop(void);

#endif /* CHG_PUMP_H */
