#include "dcdc_power.h"

#include "dcdc_controller.h"
#include "dcdc_current.h"
#include "dcdc_voltage.h"
#include "phase_pwm.h"

#include "main.h"

#include <stddef.h>

static DCDC_RuntimeConfig_t s_config;
static DCDC_PowerStatus_t s_status;
static uint32_t s_last_process_ms;
static int32_t s_ramp_current_ma;
static uint8_t s_fast_tick_divider;
static volatile bool s_fast_fault_pending;
static volatile DCDC_Fault_t s_fast_fault;

/** @brief Force DCDC output safe and latch a power-manager fault. */
static void dcdc_power_fault(DCDC_Fault_t fault, uint32_t now_ms)
{
    /* PLECS protection/interlock path: force switch command to zero,
     * disable PWM and invalidate the active control run. */
    (void)phase_pwm_set_duty_permille(DCDC_DUTY_MIN_PERMILLE);
    (void)phase_pwm_stop();
    dcdc_voltage_stop();
    DCDC_ControllerReset();
    s_status.fault = fault;
    s_status.state = DCDC_STATE_FAULT;
    s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
    s_status.state_timestamp_ms = now_ms;
}

/** @brief Initialize the DCDC lifecycle manager with PWM output disabled. */
bool DCDC_PowerInit(void)
{
    DCDC_ConfigReset(&s_config);
    s_status.state = DCDC_STATE_IDLE;
    s_status.mode = DCDC_MODE_CC;
    s_status.fault = DCDC_FAULT_NONE;
    s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
    s_status.current_reference_ma = 0;
    s_status.state_timestamp_ms = HAL_GetTick();
    s_last_process_ms = s_status.state_timestamp_ms;
    s_ramp_current_ma = 0;
    s_fast_tick_divider = 0U;
    s_fast_fault_pending = false;
    s_fast_fault = DCDC_FAULT_NONE;

    dcdc_voltage_init();
    if (!DCDC_ControllerInit(&s_config)) {
        s_status.fault = DCDC_FAULT_CONFIG;
        s_status.state = DCDC_STATE_FAULT;
        return false;
    }
    return true;
}

/** @brief Change DCDC operating mode while the plant is idle. */
bool DCDC_PowerSetMode(DCDC_PowerMode_t mode)
{
    if (mode > DCDC_MODE_CC_CV || s_status.state != DCDC_STATE_IDLE) {
        return false;
    }
    s_status.mode = mode;
    return DCDC_ControllerSetMode((DCDC_ControlMode_t)mode);
}

/** @brief Validate and apply runtime power/control limits while idle. */
bool DCDC_PowerSetConfig(const DCDC_RuntimeConfig_t *config)
{
    if (s_status.state != DCDC_STATE_IDLE ||
        !DCDC_ConfigValidate(config)) {
        return false;
    }
    s_config = *config;
    return DCDC_ControllerSetConfig(&s_config);
}

/** @brief Copy the active runtime DCDC configuration. */
bool DCDC_PowerGetConfig(DCDC_RuntimeConfig_t *config)
{
    if (config == NULL) {
        return false;
    }
    *config = s_config;
    return true;
}

/** @brief Apply PA7 current calibration before closed-loop start. */
bool DCDC_PowerSetCurrentCalibration(
    const DCDC_AdcCalibration_t *calibration)
{
    if (s_status.state != DCDC_STATE_IDLE) {
        return false;
    }
    return dcdc_current_set_calibration(calibration);
}

/** @brief Request a guarded DCDC start after config/sample validation. */
bool DCDC_PowerRequestStart(void)
{
    /* PLECS enable/start command.  Hardware feedback and calibration must be
     * valid before the plant is allowed to receive PWM. */
    if (s_status.state != DCDC_STATE_IDLE ||
        s_config.current_max_ma <= 0 ||
        s_config.overcurrent_limit_ma <= 0 ||
        s_config.overvoltage_limit_mv <= 0 ||
        s_config.voltage_setpoint_mv <= 0 ||
        !dcdc_current_is_calibrated()) {
        return false;
    }

    DCDC_ControllerReset();
    dcdc_voltage_start();
    if (phase_pwm_set_duty_permille(DCDC_DUTY_MIN_PERMILLE) != PWM_OK ||
        phase_pwm_start() != PWM_OK) {
        dcdc_power_fault(DCDC_FAULT_PWM, HAL_GetTick());
        return false;
    }

    s_ramp_current_ma = 0;
    s_status.current_reference_ma = 0;
    s_status.fault = DCDC_FAULT_NONE;
    s_status.state = (s_status.mode == DCDC_MODE_OPEN_LOOP)
        ? DCDC_STATE_OPEN_LOOP
        : DCDC_STATE_CC_START;
    s_status.state_timestamp_ms = HAL_GetTick();
    return true;
}

/** @brief Request a controlled transition to PWM-off state. */
bool DCDC_PowerRequestStop(void)
{
    /* PLECS stop command.  The power manager owns the transition to a safe
     * plant state; BLC must not stop TIM1 directly. */
    if (s_status.state == DCDC_STATE_IDLE) {
        return true;
    }
    if (s_status.state == DCDC_STATE_FAULT) {
        return false;
    }
    s_status.state = DCDC_STATE_STOPPING;
    s_status.state_timestamp_ms = HAL_GetTick();
    return true;
}

/** @brief Request PWM-off ownership handover so BLC may use ADC1/PB0. */
bool DCDC_PowerRequestMeasurementGap(void)
{
    /* PLECS measurement-gap handshake: remove DCDC excitation before ADC1
     * is handed to the BLC cell route. */
    if (s_status.state != DCDC_STATE_IDLE &&
        s_status.state != DCDC_STATE_OPEN_LOOP &&
        s_status.state != DCDC_STATE_CC_START &&
        s_status.state != DCDC_STATE_CC_RUN &&
        s_status.state != DCDC_STATE_CV_RUN) {
        return false;
    }
    s_status.state = DCDC_STATE_MEASUREMENT_GAP;
    s_status.state_timestamp_ms = HAL_GetTick();
    return true;
}

/** @brief Immediately force PWM, ADC acquisition, and PI state safe. */
void DCDC_PowerForceSafe(void)
{
    (void)phase_pwm_set_duty_permille(DCDC_DUTY_MIN_PERMILLE);
    (void)phase_pwm_stop();
    dcdc_voltage_stop();
    DCDC_ControllerReset();
    s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
    s_status.current_reference_ma = 0;
    s_status.state = DCDC_STATE_FAULT;
    s_status.fault = DCDC_FAULT_EXTERNAL_INTERLOCK;
    s_status.state_timestamp_ms = HAL_GetTick();
}

/** @brief Run lifecycle transitions outside the 80 kHz control interrupt. */
void DCDC_PowerProcess(uint32_t now_ms)
{
    if (s_fast_fault_pending) {
        s_fast_fault_pending = false;
        dcdc_power_fault(s_fast_fault, now_ms);
        return;
    }

    const bool urgent_state = s_status.state == DCDC_STATE_STOPPING ||
                              s_status.state == DCDC_STATE_MEASUREMENT_GAP;
    if (!urgent_state &&
        (uint32_t)(now_ms - s_last_process_ms) < DCDC_SUPERVISOR_PERIOD_MS) {
        return;
    }

    if (s_status.state != DCDC_STATE_IDLE &&
        s_status.state != DCDC_STATE_FAULT &&
        s_status.state != DCDC_STATE_STOPPING &&
        s_status.state != DCDC_STATE_MEASUREMENT_GAP) {
        DCDC_CurrentSample_t current_sample;
        DCDC_VoltageSample_t voltage_sample;
        const uint32_t now_us = now_ms * 1000UL;
        const uint32_t elapsed_state_ms = now_ms - s_status.state_timestamp_ms;

        if (elapsed_state_ms > 10U) {
            if (!dcdc_current_get_sample(&current_sample) ||
                !dcdc_voltage_get_sample(&voltage_sample) ||
                (uint32_t)(now_us - current_sample.timestamp_us) >
                    DCDC_ADC_STALE_TIMEOUT_US ||
                (uint32_t)(now_us - voltage_sample.timestamp_us) >
                    DCDC_ADC_STALE_TIMEOUT_US) {
                dcdc_power_fault(DCDC_FAULT_ADC, now_ms);
                return;
            }
        }
    }
    if (s_status.state == DCDC_STATE_IDLE ||
        s_status.state == DCDC_STATE_FAULT) {
        return;
    }

    /* The power-state switch is the firmware equivalent of the PLECS power
     * enable/stop state machine.  ADC callbacks own the control calculation. */
    switch (s_status.state) {
    case DCDC_STATE_STOPPING:
    case DCDC_STATE_MEASUREMENT_GAP:
        /* PLECS zero-energy branch: PWM OFF before ADC1 is released to BLC. */
        s_ramp_current_ma = 0;
        (void)DCDC_ControllerSetCurrentReference(0);
        (void)phase_pwm_set_duty_permille(DCDC_DUTY_MIN_PERMILLE);
        (void)phase_pwm_stop();
        dcdc_voltage_stop();
        s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
        s_status.current_reference_ma = 0;
        s_status.state = DCDC_STATE_IDLE;
        s_status.state_timestamp_ms = now_ms;
        return;

    case DCDC_STATE_OPEN_LOOP:
        break;

    case DCDC_STATE_CC_START:
        /* PLECS soft-start branch: ramp Iref before entering CC or CV. */
        {
            if (s_status.mode == DCDC_MODE_CC_CV) {
                /* In cascade mode the outer CV PI owns Iref.  Start from
                 * zero; do not inject a UART current reference into CV. */
                s_ramp_current_ma = 0;
                s_status.state = DCDC_STATE_CV_RUN;
                break;
            }
            const uint32_t elapsed_ms = now_ms -
                                        s_status.state_timestamp_ms;
            const uint32_t ramp_time_ms = s_config.soft_start_time_ms;

            if (ramp_time_ms == 0U || elapsed_ms >= ramp_time_ms) {
                s_ramp_current_ma = s_config.current_setpoint_ma;
                s_status.state = (s_status.mode == DCDC_MODE_CC_CV)
                    ? DCDC_STATE_CV_RUN : DCDC_STATE_CC_RUN;
            } else {
                s_ramp_current_ma = (int32_t)(((int64_t)
                    s_config.current_setpoint_ma * elapsed_ms) /
                    ramp_time_ms);
            }
        }
        break;

    case DCDC_STATE_CC_RUN:
        /* Inner CC feedback branch. */
        break;

    case DCDC_STATE_CV_RUN:
        /* Cascade CC-CV feedback branch.  The outer CV PI and inner CC PI
         * are executed by DCDC_ControllerProcess() below. */
        break;

    default:
        /* OFFSET_CAL and unknown states are not implemented in this release.
         * Do not allow them to reach the power stage. */
        dcdc_power_fault(DCDC_FAULT_CONFIG, now_ms);
        return;
    }

    if (s_status.mode != DCDC_MODE_CC_CV) {
        /* The reference is produced by the 1 ms supervisor/ramp, not by the
         * 80 kHz interrupt. */
        s_status.current_reference_ma = s_ramp_current_ma;
        (void)DCDC_ControllerSetCurrentReference(s_ramp_current_ma);
    }

    s_last_process_ms = now_ms;
}

/** @brief Execute the 80 kHz fast CC tick and schedule the 10 kHz CV tick. */
void DCDC_PowerControlTick(uint32_t now_us)
{
    if (s_status.state != DCDC_STATE_OPEN_LOOP &&
        s_status.state != DCDC_STATE_CC_START &&
        s_status.state != DCDC_STATE_CC_RUN &&
        s_status.state != DCDC_STATE_CV_RUN) {
        return;
    }
    if (++s_fast_tick_divider >= 8U) {
        s_fast_tick_divider = 0U;
        if (DCDC_ControllerSlowVoltageTick(dcdc_voltage_get_raw_fast(),
                                           now_us) == DCDC_CONTROLLER_PROTECTION) {
            s_fast_fault = DCDC_FAULT_OVERVOLTAGE;
            s_fast_fault_pending = true;
        }
    }

    if (DCDC_ControllerFastCurrentTick(dcdc_current_get_raw_fast(),
                                       dcdc_voltage_get_raw_fast(), now_us) ==
        DCDC_CONTROLLER_PROTECTION) {
        s_fast_fault = DCDC_FAULT_OVERCURRENT;
        s_fast_fault_pending = true;
        (void)phase_pwm_set_duty_permille_fast(DCDC_DUTY_MIN_PERMILLE);
        return;
    }

    s_status.duty_permille = DCDC_ControllerGetDutyCommandPermille();
    if (phase_pwm_set_duty_permille_fast(s_status.duty_permille) != PWM_OK) {
        s_fast_fault = DCDC_FAULT_PWM;
        s_fast_fault_pending = true;
    }
}

/** @brief Copy lifecycle state, fault, duty, and current reference. */
bool DCDC_PowerGetStatus(DCDC_PowerStatus_t *status)
{
    if (status == NULL) {
        return false;
    }
    *status = s_status;
    return true;
}

/** @brief Report whether ADC1 can be exclusively assigned to BLC. */
bool DCDC_PowerIsSafeToMeasure(void)
{
    return s_status.state == DCDC_STATE_IDLE;
}

uint16_t DCDC_PowerGetDutyFast(void)
{
    return s_status.duty_permille;
}
