#include "dcdc_controller.h"

#include "pi_controller.h"

#include <stddef.h>

static DCDC_RuntimeConfig_t s_config;
static DCDC_ControllerStatus_t s_status;
static PI_Controller_t s_current_pi;
static PI_Controller_t s_voltage_pi;
static uint32_t s_last_voltage_loop_us;

/** @brief Build the inner CC and outer CV PI instances from runtime config. */
static void dcdc_controller_init_pi(void)
{
    const PI_Config_t current_config = {
        .kp = s_config.current_kp,
        .ki = s_config.current_ki,
        .integrator = 0,
        .integrator_min = DCDC_DUTY_MIN_PERMILLE,
        .integrator_max = DCDC_DUTY_MAX_PERMILLE,
        .output_min = DCDC_DUTY_MIN_PERMILLE,
        .output_max = s_config.duty_max_permille,
        .sample_period_us = DCDC_CURRENT_LOOP_PERIOD_US,
        .saturated = 0U
    };
    const PI_Config_t voltage_config = {
        .kp = s_config.voltage_kp,
        .ki = s_config.voltage_ki,
        .integrator = 0,
        .integrator_min = 0,
        .integrator_max = s_config.current_limit_ma,
        .output_min = 0,
        .output_max = s_config.current_limit_ma,
        .sample_period_us = DCDC_VOLTAGE_LOOP_PERIOD_US,
        .saturated = 0U
    };
    PI_Init(&s_current_pi, &current_config);
    PI_Init(&s_voltage_pi, &voltage_config);
}

/** @brief Initialize the cascade controller in a reset, zero-duty state. */
bool DCDC_ControllerInit(const DCDC_RuntimeConfig_t *config)
{
    if (!DCDC_ConfigValidate(config)) {
        return false;
    }
    s_config = *config;
    s_status.mode = DCDC_CONTROL_MODE_CC;
    s_status.current_reference_ma = s_config.current_setpoint_ma;
    dcdc_controller_init_pi();
    DCDC_ControllerReset();
    return true;
}

/** @brief Validate and apply controller parameters while the plant is idle. */
bool DCDC_ControllerSetConfig(const DCDC_RuntimeConfig_t *config)
{
    /* PLECS parameter block update.  Reinitializing the PI objects also
     * clears their historical state when gains or limits are changed. */
    if (!DCDC_ConfigValidate(config)) {
        return false;
    }
    s_config = *config;
    s_status.current_reference_ma = s_config.current_setpoint_ma;
    dcdc_controller_init_pi();
    return true;
}

/** @brief Select open-loop, CC, or cascaded CC-CV control mode. */
bool DCDC_ControllerSetMode(DCDC_ControlMode_t mode)
{
    if (mode > DCDC_CONTROL_MODE_CC_CV) {
        return false;
    }
    s_status.mode = mode;
    PI_Reset(&s_current_pi);
    PI_Reset(&s_voltage_pi);
    return true;
}

/** @brief Set the inner-loop current reference in milliamperes. */
bool DCDC_ControllerSetCurrentReference(int32_t current_reference_ma)
{
    /* PLECS current-reference input to the inner CC controller. */
    if (current_reference_ma < 0 ||
        current_reference_ma > s_config.current_limit_ma) {
        return false;
    }
    s_status.current_reference_ma = current_reference_ma;
    return true;
}

/** @brief Set the outer-loop voltage reference in millivolts. */
bool DCDC_ControllerSetVoltageReference(int32_t voltage_reference_mv)
{
    /* PLECS voltage-reference input to the outer CV controller. */
    if (voltage_reference_mv < 0) {
        return false;
    }
    s_config.voltage_setpoint_mv = voltage_reference_mv;
    PI_Reset(&s_voltage_pi);
    return true;
}

/** @brief Reset both PI integrators and clear the duty command. */
void DCDC_ControllerReset(void)
{
    /* PLECS controller reset used on stop/fault/startup; clears both PI
     * integrators so a previous run cannot inject a duty step. */
    PI_Reset(&s_current_pi);
    PI_Reset(&s_voltage_pi);
    s_status.current_reference_ma = 0;
    s_status.duty_command_permille = 0U;
    s_status.last_current_sequence = 0U;
    s_status.last_voltage_sequence = 0U;
    s_status.voltage_protection_trip = false;
    s_status.current_protection_trip = false;
    s_last_voltage_loop_us = 0U;
}

/** @brief Execute one validated CC/CV cascade update. */
DCDC_ControllerResult_t DCDC_ControllerProcess(
    const DCDC_CurrentSample_t *current_sample,
    const DCDC_VoltageSample_t *voltage_sample,
    uint32_t now_us)
{
    /* DCDC cascade controller overview:
     *
     *   Release A / CC:
     *       Iref - Iout(PA7) -> current PI -> duty PWM
     *
     *   Release B / CC-CV:
     *       Vset - Vout(PA6) -> voltage PI -> Iref limit
     *       Iref - Iout(PA7) -> current PI -> duty PWM
     *
     * The voltage loop is deliberately slower than the current loop.  The
     * current loop runs once for every new PA7 sample; the voltage loop runs
     * at DCDC_VOLTAGE_LOOP_PERIOD_US.  PB0/BLC is not used in either PI.
     */
    if (current_sample == NULL || !current_sample->valid ||
        current_sample->sequence == s_status.last_current_sequence) {
        return DCDC_CONTROLLER_STALE_SAMPLE;
    }

    if (voltage_sample == NULL || !voltage_sample->valid ||
        (uint32_t)(now_us - voltage_sample->timestamp_us) >
            DCDC_ADC_STALE_TIMEOUT_US) {
        return DCDC_CONTROLLER_STALE_SAMPLE;
    }

    if ((s_config.overcurrent_limit_ma > 0) &&
        current_sample->current_ma > s_config.overcurrent_limit_ma) {
        s_status.current_protection_trip = true;
        s_status.duty_command_permille = 0U;
        return DCDC_CONTROLLER_PROTECTION;
    }
    if ((s_config.overvoltage_limit_mv > 0) &&
        (int32_t)voltage_sample->voltage_mv >
            s_config.overvoltage_limit_mv) {
        s_status.voltage_protection_trip = true;
        s_status.duty_command_permille = 0U;
        return DCDC_CONTROLLER_PROTECTION;
    }

    /* This switch is the firmware equivalent of the PLECS control-mode
     * selector:
     *   OPEN_LOOP -> fixed commissioning duty
     *   CC        -> current PI -> duty
     *   CC_CV     -> voltage PI -> Iref -> current PI -> duty
     */
    switch (s_status.mode) {
    case DCDC_CONTROL_MODE_OPEN_LOOP:
        /* Commissioning-only mode: no feedback. */
        s_status.duty_command_permille = s_config.open_loop_duty_permille;
        break;

    case DCDC_CONTROL_MODE_CC:
        /* PLECS CC branch: Iref - Iout(PA7) -> current PI -> duty. */
        {
            const int32_t current_error = s_status.current_reference_ma -
                                           current_sample->current_ma;
            s_status.duty_command_permille = (uint16_t)PI_Update(
                &s_current_pi, current_error, DCDC_CURRENT_LOOP_PERIOD_US);
        }
        break;

    case DCDC_CONTROL_MODE_CC_CV:
        /* PLECS outer CV branch: Vset - Vout(PA6) -> voltage PI -> Iref. */
        if ((uint32_t)(now_us - s_last_voltage_loop_us) >=
            DCDC_VOLTAGE_LOOP_PERIOD_US) {
            const int32_t voltage_error =
                s_config.voltage_setpoint_mv -
                (int32_t)voltage_sample->voltage_mv;
            s_status.current_reference_ma = PI_Update(
                &s_voltage_pi, voltage_error, DCDC_VOLTAGE_LOOP_PERIOD_US);
            if (s_status.current_reference_ma > s_config.current_limit_ma) {
                s_status.current_reference_ma = s_config.current_limit_ma;
            }
            s_last_voltage_loop_us = now_us;
            s_status.last_voltage_sequence = voltage_sample->sequence;
        }

        /* PLECS inner CC branch: Iref - Iout(PA7) -> current PI -> duty. */
        {
            const int32_t current_error = s_status.current_reference_ma -
                                           current_sample->current_ma;
            s_status.duty_command_permille = (uint16_t)PI_Update(
                &s_current_pi, current_error, DCDC_CURRENT_LOOP_PERIOD_US);
        }
        break;

    default:
        /* Invalid mode is an interlock condition, never a request for duty. */
        s_status.duty_command_permille = DCDC_DUTY_MIN_PERMILLE;
        return DCDC_CONTROLLER_INVALID;
    }

    if (s_status.duty_command_permille > s_config.duty_max_permille) {
        s_status.duty_command_permille = s_config.duty_max_permille;
    }
    s_status.last_current_sequence = current_sample->sequence;
    return DCDC_CONTROLLER_OK;
}

/** @brief Copy the active controller configuration to the caller. */
bool DCDC_ControllerGetConfig(DCDC_RuntimeConfig_t *config)
{
    if (config == NULL) {
        return false;
    }
    *config = s_config;
    return true;
}

/** @brief Copy controller status, protection flags, and sample sequences. */
bool DCDC_ControllerGetStatus(DCDC_ControllerStatus_t *status)
{
    if (status == NULL) {
        return false;
    }
    *status = s_status;
    return true;
}

/** @brief Return the clamped duty command for the PWM owner. */
uint16_t DCDC_ControllerGetDutyCommandPermille(void)
{
    return s_status.duty_command_permille;
}
