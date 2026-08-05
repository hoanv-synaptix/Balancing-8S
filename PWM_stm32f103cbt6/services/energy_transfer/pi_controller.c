#include "pi_controller.h"
#include "dcdc_config.h"

#include <stddef.h>
#include <stdbool.h>

/** @brief Saturate a signed intermediate value to a configured range. */
static int32_t pi_clamp(int64_t value, int32_t minimum, int32_t maximum)
{
    if (value < minimum) {
        return minimum;
    }
    if (value > maximum) {
        return maximum;
    }
    return (int32_t)value;
}

/** @brief Initialize a PI instance and clear its history. */
void PI_Init(PI_Controller_t *pi, const PI_Config_t *config)
{
    if (pi == NULL || config == NULL) {
        return;
    }
    *pi = *config;
    PI_Reset(pi);
}

/** @brief Clear the PI integrator and saturation indication. */
void PI_Reset(PI_Controller_t *pi)
{
    if (pi != NULL) {
        pi->integrator = 0;
        pi->saturated = 0U;
    }
}

/** @brief Execute one fixed-point PI update with conditional anti-windup. */
int32_t PI_Update(PI_Controller_t *pi, int32_t error, uint32_t dt_us)
{
    /* Generic fixed-point PI step.
     *
     * The caller supplies the physical-unit error and elapsed time.  The
     * proportional term reacts immediately; the integral term is updated
     * only when it will not drive an already saturated output farther into
     * saturation.  This is the common anti-windup implementation used by
     * both the DCDC current loop and voltage loop.
     */
    if (pi == NULL || dt_us == 0U) {
        return 0;
    }

    const int64_t proportional = ((int64_t)pi->kp * error) /
                                 DCDC_PI_GAIN_SCALE;
    const int64_t integral_delta = ((int64_t)pi->ki * error * dt_us) /
                                   ((int64_t)DCDC_PI_GAIN_SCALE *
                                    DCDC_PI_TIME_SCALE_US);
    const int32_t candidate_integrator = pi_clamp(
        (int64_t)pi->integrator + integral_delta,
        pi->integrator_min,
        pi->integrator_max);
    const int32_t unclamped = pi_clamp(
        proportional + candidate_integrator,
        INT32_MIN,
        INT32_MAX);
    const int32_t output = pi_clamp(unclamped,
                                    pi->output_min,
                                    pi->output_max);

    /* Conditional integration prevents the integrator from pushing farther
     * into an active output limit. */
    const bool driving_high = (unclamped > pi->output_max && error > 0);
    const bool driving_low = (unclamped < pi->output_min && error < 0);
    if (!driving_high && !driving_low) {
        pi->integrator = candidate_integrator;
    }
    pi->saturated = (output != unclamped) ? 1U : 0U;
    return output;
}

/** @brief Update PI gains and reset state to prevent a stale duty step. */
void PI_SetGains(PI_Controller_t *pi, int32_t kp, int32_t ki)
{
    if (pi != NULL) {
        pi->kp = kp;
        pi->ki = ki;
        PI_Reset(pi);
    }
}
