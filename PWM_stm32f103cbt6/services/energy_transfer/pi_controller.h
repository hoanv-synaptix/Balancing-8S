#ifndef PI_CONTROLLER_H
#define PI_CONTROLLER_H

#include <stdint.h>

typedef struct
{
    int32_t kp;
    int32_t ki;
    int32_t integrator;
    int32_t integrator_min;
    int32_t integrator_max;
    int32_t output_min;
    int32_t output_max;
    uint32_t sample_period_us;
    uint8_t saturated;
    /* Precomputed coefficients for the fixed-period fast control path. */
    int64_t fast_integrator_q32;
    int64_t kp_q32;
    int64_t ki_dt_q32;
} PI_Controller_t;

typedef PI_Controller_t PI_Config_t;

/**
 * @brief Initialize a fixed-point PI controller.
 * @param pi     Destination controller; NULL is ignored.
 * @param config  Gains, limits and nominal sample period; NULL is ignored.
 * @sideeffect   Copies configuration and clears the integrator.
 */
void PI_Init(PI_Controller_t *pi, const PI_Config_t *config);

/**
 * @brief Reset controller history after start, stop, fault or retuning.
 * @param pi  Controller instance; NULL is ignored.
 * @sideeffect Clears integrator and saturation status.
 */
void PI_Reset(PI_Controller_t *pi);

/**
 * @brief Execute one PI update with output limiting and anti-windup.
 * @param pi     Controller instance; NULL returns zero.
 * @param error  Signed control error in the caller's engineering unit.
 * @param dt_us  Actual elapsed time in microseconds; zero returns zero.
 * @return Clamped controller output in the configured output unit.
 * @sideeffect Updates integrator and saturation status.
 */
int32_t PI_Update(PI_Controller_t *pi, int32_t error, uint32_t dt_us);

/** @brief Update PI with a caller-supplied output window and anti-windup. */
int32_t PI_UpdateLimited(PI_Controller_t *pi, int32_t error, uint32_t dt_us,
                         int32_t output_min, int32_t output_max);

/** @brief Execute one PI update with nanosecond timing precision. */
int32_t PI_UpdateNs(PI_Controller_t *pi, int32_t error, uint32_t dt_ns);

/** @brief Execute a precomputed fixed-period PI update without division. */
int32_t PI_UpdateFast(PI_Controller_t *pi, int32_t error);

/** @brief Prepare fixed-point coefficients for the fast PI period. */
void PI_PrepareFast(PI_Controller_t *pi, uint32_t dt_ns);

/**
 * @brief Change PI gains and clear historical state.
 * @param pi  Controller instance; NULL is ignored.
 * @param kp  Proportional gain scaled by DCDC_PI_GAIN_SCALE.
 * @param ki  Integral gain scaled by DCDC_PI_GAIN_SCALE.
 * @sideeffect Resets the integrator to prevent a duty discontinuity.
 */
void PI_SetGains(PI_Controller_t *pi, int32_t kp, int32_t ki);

#endif
