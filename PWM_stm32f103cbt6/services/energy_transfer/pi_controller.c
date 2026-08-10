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
    PI_PrepareFast(pi, config->sample_period_us * 1000UL);
    PI_Reset(pi);
}

/** @brief Clear the PI integrator and saturation indication. */
void PI_Reset(PI_Controller_t *pi)
{
    if (pi != NULL) {
        pi->integrator = 0;
        pi->fast_integrator_q32 = 0;
        pi->saturated = 0U;
    }
}

/** @brief Execute one fixed-point PI update with conditional anti-windup. */
static int32_t pi_update_ns(PI_Controller_t *pi, int32_t error,
                            uint32_t dt_ns, int32_t output_min,
                            int32_t output_max)
{
    /* Generic fixed-point PI step.
     *
     * The caller supplies the physical-unit error and elapsed time.  The
     * proportional term reacts immediately; the integral term is updated
     * only when it will not drive an already saturated output farther into
     * saturation.  This is the common anti-windup implementation used by
     * both the DCDC current loop and voltage loop.
     */
    if (pi == NULL || dt_ns == 0U || output_min > output_max) {
        return 0;
    }

    if (output_min < pi->output_min) {
        output_min = pi->output_min;
    } else if (output_min > pi->output_max) {
        output_min = pi->output_max;
    }
    if (output_max > pi->output_max) {
        output_max = pi->output_max;
    } else if (output_max < pi->output_min) {
        output_max = pi->output_min;
    }
    if (output_min > output_max) {
        return output_min;
    }

    const int64_t proportional = ((int64_t)pi->kp * error) /
                                 DCDC_PI_GAIN_SCALE;
    const int64_t integral_delta = ((int64_t)pi->ki * error * dt_ns) /
                                   ((int64_t)DCDC_PI_GAIN_SCALE *
                                    1000000000LL);
    const int32_t candidate_integrator = pi_clamp(
        (int64_t)pi->integrator + integral_delta,
        pi->integrator_min,
        pi->integrator_max);
    const int32_t unclamped = pi_clamp(
        proportional + candidate_integrator,
        INT32_MIN,
        INT32_MAX);
    const int32_t output = pi_clamp(unclamped, output_min, output_max);

    /* Conditional integration prevents the integrator from pushing farther
     * into an active output limit. */
    const bool driving_high = (unclamped > output_max && error > 0);
    const bool driving_low = (unclamped < output_min && error < 0);
    if (!driving_high && !driving_low) {
        pi->integrator = candidate_integrator;
    }
    pi->saturated = (output != unclamped) ? 1U : 0U;
    return output;
}

int32_t PI_Update(PI_Controller_t *pi, int32_t error, uint32_t dt_us)
{
    if (pi == NULL) {
        return 0;
    }
    return pi_update_ns(pi, error, dt_us * 1000UL,
                        pi->output_min, pi->output_max);
}

int32_t PI_UpdateLimited(PI_Controller_t *pi, int32_t error, uint32_t dt_us,
                         int32_t output_min, int32_t output_max)
{
    return pi_update_ns(pi, error, dt_us * 1000UL,
                        output_min, output_max);
}

int32_t PI_UpdateNs(PI_Controller_t *pi, int32_t error, uint32_t dt_ns)
{
    if (pi == NULL) {
        return 0;
    }
    return pi_update_ns(pi, error, dt_ns,
                        pi->output_min, pi->output_max);
}

void PI_PrepareFast(PI_Controller_t *pi, uint32_t dt_ns)
{
    if (pi == NULL || dt_ns == 0U) {
        return;
    }
    pi->kp_q32 = ((int64_t)pi->kp * 4294967296LL) /
                 DCDC_PI_GAIN_SCALE;
    pi->ki_dt_q32 = ((int64_t)pi->ki * dt_ns * 4294967296LL) /
                    ((int64_t)DCDC_PI_GAIN_SCALE * 1000000000LL);
}

int32_t PI_UpdateFast(PI_Controller_t *pi, int32_t error)
{
    if (pi == NULL) {
        return 0;
    }

    const int64_t proportional_q32 = pi->kp_q32 * error;
    const int64_t integral_delta_q32 = pi->ki_dt_q32 * error;
    const int64_t integrator_min_q32 = (int64_t)pi->integrator_min * 4294967296LL;
    const int64_t integrator_max_q32 = (int64_t)pi->integrator_max * 4294967296LL;
    int64_t candidate_integrator_q32 = pi->fast_integrator_q32 +
                                       integral_delta_q32;
    if (candidate_integrator_q32 < integrator_min_q32) {
        candidate_integrator_q32 = integrator_min_q32;
    } else if (candidate_integrator_q32 > integrator_max_q32) {
        candidate_integrator_q32 = integrator_max_q32;
    }
    const int64_t unclamped_q32 = proportional_q32 + candidate_integrator_q32;
    int64_t output = unclamped_q32 >> 32;
    if (output < pi->output_min) {
        output = pi->output_min;
    } else if (output > pi->output_max) {
        output = pi->output_max;
    }
    const bool driving_high = (unclamped_q32 >
                               (int64_t)pi->output_max * 4294967296LL && error > 0);
    const bool driving_low = (unclamped_q32 <
                               (int64_t)pi->output_min * 4294967296LL && error < 0);
    if (!driving_high && !driving_low) {
        pi->fast_integrator_q32 = candidate_integrator_q32;
        pi->integrator = (int32_t)(candidate_integrator_q32 >> 32);
    }
    pi->saturated = (unclamped_q32 <
                     (int64_t)pi->output_min * 4294967296LL ||
                     unclamped_q32 >
                     (int64_t)pi->output_max * 4294967296LL) ? 1U : 0U;
    return (int32_t)output;
}

/** @brief Update PI gains and reset state to prevent a stale duty step. */
void PI_SetGains(PI_Controller_t *pi, int32_t kp, int32_t ki)
{
    if (pi != NULL) {
        pi->kp = kp;
        pi->ki = ki;
        PI_PrepareFast(pi, pi->sample_period_us * 1000UL);
        PI_Reset(pi);
    }
}
