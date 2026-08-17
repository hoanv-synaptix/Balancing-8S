#include "dcdc_power.h"

#include "dcdc_controller.h"
#include "dcdc_current.h"
#include "dcdc_voltage.h"
#include "phase_pwm.h"
#include "adc.h"

#include "main.h"
#include "logger.h"

#include <stddef.h>

static DCDC_RuntimeConfig_t s_config;
static DCDC_PowerStatus_t s_status;
static uint32_t s_last_process_ms;
static int32_t s_ramp_current_ma;
static uint8_t s_fast_tick_divider;
static volatile int32_t s_cv_current_limit_ma;
static volatile uint32_t s_current_tick_count;
static volatile uint32_t s_voltage_tick_count;
static volatile bool s_fast_fault_pending;
static volatile DCDC_Fault_t s_fast_fault;
static uint32_t s_protection_recovery_deadline_ms;
static uint32_t s_protection_stable_since_ms;

const char *DCDC_StateToString(DCDC_State_t state)
{
    switch (state) {
    case DCDC_STATE_IDLE:            return "IDLE";
    case DCDC_STATE_OFFSET_CAL:     return "OFFSET_CAL";
    case DCDC_STATE_OPEN_LOOP:      return "OPEN_LOOP";
    case DCDC_STATE_CC_START:       return "CC_START";
    case DCDC_STATE_CC_RUN:         return "CC_RUN";
    case DCDC_STATE_CV_RUN:         return "CV_RUN";
    case DCDC_STATE_STOPPING:       return "STOPPING";
    case DCDC_STATE_MEASUREMENT_GAP:return "MEASUREMENT_GAP";
    case DCDC_STATE_PROTECTION_RECOVERY:return "PROTECTION_RECOVERY";
    case DCDC_STATE_FAULT:          return "FAULT";
    default:                        return "UNKNOWN";
    }
}

const char *DCDC_ModeToString(DCDC_PowerMode_t mode)
{
    switch (mode) {
    case DCDC_MODE_OPEN_LOOP: return "OPEN_LOOP";
    case DCDC_MODE_CC:        return "CC";
    case DCDC_MODE_CC_CV:     return "CC_CV";
    default:                  return "UNKNOWN";
    }
}

const char *DCDC_FaultToString(DCDC_Fault_t fault)
{
    switch (fault) {
    case DCDC_FAULT_NONE:              return "NONE";
    case DCDC_FAULT_CONFIG:            return "CONFIG";
    case DCDC_FAULT_ADC:               return "ADC";
    case DCDC_FAULT_OVERVOLTAGE:       return "OVERVOLTAGE";
    case DCDC_FAULT_OVERCURRENT:       return "OVERCURRENT";
    case DCDC_FAULT_STARTUP_TIMEOUT:   return "STARTUP_TIMEOUT";
    case DCDC_FAULT_STOP_TIMEOUT:      return "STOP_TIMEOUT";
    case DCDC_FAULT_PWM:               return "PWM";
    case DCDC_FAULT_EXTERNAL_INTERLOCK:return "EXTERNAL_INTERLOCK";
    default:                           return "UNKNOWN";
    }
}

static uint32_t dcdc_sample_age_us(uint32_t now_us, uint32_t timestamp_us)
{
    /* ADC callback and main loop are concurrent.  A sample may be published
     * a few microseconds after the loop captured its timestamp; never turn
     * that small forward skew into an unsigned 32-bit underflow. */
    return (now_us >= timestamp_us) ? (now_us - timestamp_us) : 0U;
}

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
    s_status.current_reference_ma = 0;
    s_status.current_reference_limit_ma = 0;
    s_cv_current_limit_ma = 0;
    s_status.state_timestamp_ms = now_ms;
}

static bool dcdc_is_protection_fault(DCDC_Fault_t fault)
{
    return fault == DCDC_FAULT_OVERVOLTAGE ||
           fault == DCDC_FAULT_OVERCURRENT;
}

static void dcdc_power_protection_fault(DCDC_Fault_t fault,
                                         uint32_t now_ms)
{
    (void)phase_pwm_set_duty_permille(DCDC_DUTY_MIN_PERMILLE);
    (void)phase_pwm_stop();
    dcdc_voltage_stop();
    DCDC_ControllerReset();
    s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
    s_status.current_reference_ma = 0;
    s_status.current_reference_limit_ma = 0;
    s_cv_current_limit_ma = 0;
    s_status.fault = fault;
    s_status.last_protection_fault = fault;
    if (s_status.protection_trip_count < UINT8_MAX) {
        s_status.protection_trip_count++;
    }
    s_status.state_timestamp_ms = now_ms;
    s_protection_recovery_deadline_ms =
        now_ms + DCDC_RECOVERY_COOLDOWN_MS;
    s_status.recovery_remaining_ms = DCDC_RECOVERY_COOLDOWN_MS;

    if (s_status.protection_trip_count >=
        DCDC_PROTECTION_MAX_CONSECUTIVE_TRIPS) {
        s_status.protection_lockout = true;
        s_status.state = DCDC_STATE_FAULT;
        s_status.recovery_remaining_ms = 0U;
    } else {
        s_status.state = DCDC_STATE_PROTECTION_RECOVERY;
    }
}

/** @brief Initialize the DCDC lifecycle manager with PWM output disabled. */
bool DCDC_PowerInit(void)
{
    DCDC_ConfigReset(&s_config);
    s_status.state = DCDC_STATE_IDLE;
    s_status.mode = DCDC_MODE_CC_CV;
    s_status.fault = DCDC_FAULT_NONE;
    s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
    s_status.current_reference_ma = 0;
    s_status.current_reference_limit_ma = 0;
    s_status.state_timestamp_ms = HAL_GetTick();
    s_last_process_ms = s_status.state_timestamp_ms;
    s_ramp_current_ma = 0;
    s_fast_tick_divider = 0U;
    s_cv_current_limit_ma = 0;
    s_current_tick_count = 0U;
    s_voltage_tick_count = 0U;
    s_fast_fault_pending = false;
    s_fast_fault = DCDC_FAULT_NONE;
    s_protection_recovery_deadline_ms = 0U;
    s_protection_stable_since_ms = 0U;
    s_status.protection_trip_count = 0U;
    s_status.last_protection_fault = DCDC_FAULT_NONE;
    s_status.protection_lockout = false;
    s_status.recovery_remaining_ms = 0U;

    if (!dcdc_voltage_init()) {
        s_status.fault = DCDC_FAULT_ADC;
        s_status.state = DCDC_STATE_FAULT;
        return false;
    }
    if (!DCDC_ControllerInit(&s_config)) {
        s_status.fault = DCDC_FAULT_CONFIG;
        s_status.state = DCDC_STATE_FAULT;
        return false;
    }
    if (!DCDC_ControllerSetMode(DCDC_MODE_CC_CV)) {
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
static bool dcdc_power_request_start_internal(void)
{
    /* PLECS enable/start command.  Hardware feedback and calibration must be
     * valid before the plant is allowed to receive PWM. */
    if (s_status.state != DCDC_STATE_IDLE ||
        s_config.overcurrent_limit_ma <= 0 ||
        s_config.overvoltage_limit_mv <= 0 ||
        !dcdc_current_is_calibrated() ||
        !adc_is_vdda_valid()) {
        LOGW("DCDC", "start rejected VDDA valid=%u vdda=%lumV "
             "vrefint_raw=%lu\r\n",
             adc_is_vdda_valid() ? 1U : 0U,
             (unsigned long)(adc_get_vdd_uv() / 1000UL),
             (unsigned long)adc_get_vrefint_raw());
        return false;
    }
    if (s_status.mode != DCDC_MODE_OPEN_LOOP &&
        (s_config.current_max_ma <= 0 ||
         s_config.voltage_setpoint_mv <= 0)) {
        LOGW("DCDC", "start rejected control setpoints Vset=%ld "
             "Imax=%ld\r\n",
             (long)s_config.voltage_setpoint_mv,
             (long)s_config.current_max_ma);
        return false;
    }
    const uint32_t measurable_voltage_mv = DCDC_ConvertPa6ToVoutMv(
        (uint16_t)(DCDC_ADC_RESOLUTION_COUNTS - 1U), adc_get_vdd_uv());
    const int32_t measurable_current_ma = dcdc_current_get_measurable_max_ma();
    if ((uint32_t)s_config.overvoltage_limit_mv >= measurable_voltage_mv ||
        s_config.overcurrent_limit_ma >= measurable_current_ma) {
        LOGW("DCDC", "start rejected protection range ovp=%ld/%lu "
             "ocp=%ld/%ld\r\n",
             (long)s_config.overvoltage_limit_mv,
             (unsigned long)measurable_voltage_mv,
             (long)s_config.overcurrent_limit_ma,
             (long)measurable_current_ma);
        return false;
    }

    DCDC_ControllerReset();
    if (!dcdc_voltage_start()) {
        dcdc_power_fault(DCDC_FAULT_ADC, HAL_GetTick());
        return false;
    }
    if (phase_pwm_set_duty_permille(DCDC_DUTY_MIN_PERMILLE) != PWM_OK ||
        phase_pwm_start() != PWM_OK) {
        dcdc_power_fault(DCDC_FAULT_PWM, HAL_GetTick());
        return false;
    }

    s_ramp_current_ma = 0;
    s_cv_current_limit_ma = 0;
    s_fast_tick_divider = 0U;
    s_current_tick_count = 0U;
    s_voltage_tick_count = 0U;
    s_status.current_reference_ma = 0;
    s_status.current_reference_limit_ma = 0;
    if (s_status.last_protection_fault == DCDC_FAULT_NONE) {
        s_status.fault = DCDC_FAULT_NONE;
    }
    s_status.state = (s_status.mode == DCDC_MODE_OPEN_LOOP)
        ? DCDC_STATE_OPEN_LOOP
        : DCDC_STATE_CC_START;
    s_status.state_timestamp_ms = HAL_GetTick();
    s_protection_stable_since_ms = s_status.state_timestamp_ms;
    return true;
}

bool DCDC_PowerRequestStart(void)
{
    return dcdc_power_request_start_internal();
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
    if (s_status.state == DCDC_STATE_PROTECTION_RECOVERY) {
        return true;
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
    s_status.current_reference_limit_ma = 0;
    s_cv_current_limit_ma = 0;
    s_status.state = DCDC_STATE_FAULT;
    s_status.fault = DCDC_FAULT_EXTERNAL_INTERLOCK;
    s_status.state_timestamp_ms = HAL_GetTick();
}

bool DCDC_PowerCheckProtectionRecovery(void)
{
    uint16_t voltage_raw;
    uint16_t current_raw;
    if ((s_status.state != DCDC_STATE_PROTECTION_RECOVERY &&
         s_status.state != DCDC_STATE_FAULT) ||
        !adc_is_vdda_valid() ||
        !adc_read_dcdc_feedback_raw(&voltage_raw, &current_raw)) {
        return false;
    }

    const uint32_t voltage_mv = DCDC_ConvertPa6ToVoutMv(
        voltage_raw, adc_get_vdd_uv());
    const int32_t current_ma = dcdc_current_raw_to_ma_fast(current_raw);
    const uint32_t ovp_recovery_mv =
        ((uint32_t)s_config.overvoltage_limit_mv *
         DCDC_OVP_RECOVERY_THRESHOLD_PERMILLE) / 1000U;
    const int32_t ocp_recovery_ma =
        (s_config.overcurrent_limit_ma *
         (int32_t)DCDC_OCP_RECOVERY_THRESHOLD_PERMILLE) / 1000;

    return voltage_mv < ovp_recovery_mv && current_ma < ocp_recovery_ma;
}

bool DCDC_PowerRecoverToIdle(void)
{
    if (s_status.state == DCDC_STATE_IDLE) {
        return true;
    }
    if (s_status.state != DCDC_STATE_FAULT &&
        s_status.state != DCDC_STATE_PROTECTION_RECOVERY) {
        return false;
    }
    if (!adc_is_vdda_valid() || s_status.duty_permille != 0U ||
        s_status.current_reference_ma != 0 ||
        s_status.current_reference_limit_ma != 0) {
        return false;
    }
    if ((s_status.fault == DCDC_FAULT_OVERVOLTAGE ||
         s_status.fault == DCDC_FAULT_OVERCURRENT) &&
        !DCDC_PowerCheckProtectionRecovery()) {
        return false;
    }

    DCDC_ControllerReset();
    dcdc_voltage_stop();
    s_ramp_current_ma = 0;
    s_cv_current_limit_ma = 0;
    s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
    s_status.current_reference_ma = 0;
    s_status.current_reference_limit_ma = 0;
    s_status.fault = DCDC_FAULT_NONE;
    s_status.last_protection_fault = DCDC_FAULT_NONE;
    s_status.protection_trip_count = 0U;
    s_status.protection_lockout = false;
    s_status.recovery_remaining_ms = 0U;
    s_status.state = DCDC_STATE_IDLE;
    s_status.state_timestamp_ms = HAL_GetTick();
    s_protection_recovery_deadline_ms = 0U;
    s_protection_stable_since_ms = s_status.state_timestamp_ms;
    return true;
}

/** @brief Run lifecycle transitions outside the 10 kHz control interrupt. */
void DCDC_PowerProcess(uint32_t now_ms)
{
    /* app_main_loop() performs BLC/UART work before reaching this function.
     * Refresh the time here so ADC stale checks use the current supervisor
     * timestamp instead of an old timestamp captured at loop entry. */
    now_ms = HAL_GetTick();

    DCDC_AdcDiagnostics_t adc_diagnostics;
    if (g_dcdc_dma_error || g_dcdc_adc_error) {
        (void)dcdc_voltage_get_diagnostics(&adc_diagnostics);
        LOGE("DCDC", "ADC/DMA error dma=%u adc=%u cb=%lu seq=%lu "
             "isr=0x%08lx adc_err=0x%08lx\r\n",
             g_dcdc_dma_error ? 1U : 0U,
             g_dcdc_adc_error ? 1U : 0U,
             (unsigned long)adc_diagnostics.callback_count,
             (unsigned long)adc_diagnostics.sequence,
             (unsigned long)adc_diagnostics.last_dma_isr,
             (unsigned long)adc_diagnostics.last_adc_error);
        g_dcdc_dma_error = false;
        g_dcdc_adc_error = false;
        if (s_status.state != DCDC_STATE_IDLE &&
            s_status.state != DCDC_STATE_FAULT &&
            s_status.state != DCDC_STATE_PROTECTION_RECOVERY) {
            dcdc_power_fault(DCDC_FAULT_ADC, now_ms);
            return;
        }
    }

    if (s_fast_fault_pending) {
        s_fast_fault_pending = false;
        if (dcdc_is_protection_fault(s_fast_fault)) {
            dcdc_power_protection_fault(s_fast_fault, now_ms);
        } else {
            dcdc_power_fault(s_fast_fault, now_ms);
        }
        return;
    }

    const bool urgent_state = s_status.state == DCDC_STATE_STOPPING ||
                              s_status.state == DCDC_STATE_MEASUREMENT_GAP;
    if (!urgent_state &&
        (uint32_t)(now_ms - s_last_process_ms) < DCDC_SUPERVISOR_PERIOD_MS) {
        return;
    }

    if (s_status.state == DCDC_STATE_PROTECTION_RECOVERY) {
        if ((int32_t)(s_protection_recovery_deadline_ms - now_ms) > 0) {
            s_status.recovery_remaining_ms =
                s_protection_recovery_deadline_ms - now_ms;
            s_last_process_ms = now_ms;
            return;
        }
        s_status.recovery_remaining_ms = 0U;
        if (DCDC_PowerCheckProtectionRecovery()) {
            s_status.state = DCDC_STATE_IDLE;
            s_status.state_timestamp_ms = now_ms;
        }
        s_last_process_ms = now_ms;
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
            const bool has_current = dcdc_current_get_sample(&current_sample);
            const bool has_voltage = dcdc_voltage_get_sample(&voltage_sample);
            const bool current_stale =
                has_current &&
                dcdc_sample_age_us(now_us, current_sample.timestamp_us) >
                DCDC_ADC_STALE_TIMEOUT_US;
            const bool voltage_stale =
                has_voltage &&
                dcdc_sample_age_us(now_us, voltage_sample.timestamp_us) >
                DCDC_ADC_STALE_TIMEOUT_US;
            if (!has_current || !has_voltage || current_stale || voltage_stale) {
                (void)dcdc_voltage_get_diagnostics(&adc_diagnostics);
                LOGE("DCDC", "ADC stale now=%lu age_v=%lu age_i=%lu "
                     "cb=%lu seq=%lu last_cb=%lu dma_err=%lu adc_err=%lu "
                     "isr=0x%08lx adc_code=0x%08lx\r\n",
                     (unsigned long)now_ms,
                     has_voltage ? (unsigned long)dcdc_sample_age_us(
                         now_us, voltage_sample.timestamp_us) : 0UL,
                     has_current ? (unsigned long)dcdc_sample_age_us(
                         now_us, current_sample.timestamp_us) : 0UL,
                     (unsigned long)adc_diagnostics.callback_count,
                     (unsigned long)adc_diagnostics.sequence,
                     (unsigned long)adc_diagnostics.last_callback_ms,
                     (unsigned long)adc_diagnostics.dma_error_count,
                     (unsigned long)adc_diagnostics.adc_error_count,
                     (unsigned long)adc_diagnostics.last_dma_isr,
                     (unsigned long)adc_diagnostics.last_adc_error);
                dcdc_power_fault(DCDC_FAULT_ADC, now_ms);
                return;
            }
        }
    }
    if (s_status.state != DCDC_STATE_IDLE &&
        s_status.state != DCDC_STATE_FAULT &&
        s_status.protection_trip_count != 0U &&
        (uint32_t)(now_ms - s_protection_stable_since_ms) >=
        DCDC_PROTECTION_STABLE_RESET_MS) {
        s_status.protection_trip_count = 0U;
        s_status.last_protection_fault = DCDC_FAULT_NONE;
        s_status.fault = DCDC_FAULT_NONE;
        s_status.protection_lockout = false;
    }

    if (s_status.state == DCDC_STATE_IDLE ||
        s_status.state == DCDC_STATE_FAULT) {
        return;
    }

    if (s_status.mode == DCDC_MODE_CC_CV &&
        (s_status.state == DCDC_STATE_CC_START ||
         s_status.state == DCDC_STATE_CV_RUN)) {
        const uint32_t elapsed_ms = now_ms - s_status.state_timestamp_ms;
        if (elapsed_ms >= s_config.soft_start_time_ms) {
            s_cv_current_limit_ma = s_config.current_max_ma;
        } else {
            s_cv_current_limit_ma = (int32_t)(((int64_t)
                s_config.current_max_ma * elapsed_ms) /
                s_config.soft_start_time_ms);
        }
        s_status.current_reference_limit_ma = s_cv_current_limit_ma;
    }

    /* The power-state switch is the firmware equivalent of the PLECS power
     * enable/stop state machine.  ADC callbacks own the control calculation. */
    switch (s_status.state) {
    case DCDC_STATE_STOPPING:
    case DCDC_STATE_MEASUREMENT_GAP:
        /* PLECS zero-energy branch: PWM OFF before ADC1 is released to BLC. */
        s_ramp_current_ma = 0;
        s_cv_current_limit_ma = 0;
        (void)DCDC_ControllerSetCurrentReference(0);
        (void)phase_pwm_set_duty_permille(DCDC_DUTY_MIN_PERMILLE);
        (void)phase_pwm_stop();
        DCDC_ChargeCaptureBeginDecay();
        if (!DCDC_ChargeCaptureDecayComplete()) {
            s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
            s_status.current_reference_ma = 0;
            s_status.current_reference_limit_ma = 0;
            return;
        }
        dcdc_voltage_stop();
        s_status.duty_permille = DCDC_DUTY_MIN_PERMILLE;
        s_status.current_reference_ma = 0;
        s_status.current_reference_limit_ma = 0;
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
                    s_config.current_setpoint_ma * elapsed_ms) / ramp_time_ms);
            }
        }
        break;

    case DCDC_STATE_CC_RUN:
        /* Inner CC feedback branch. */
        break;

    case DCDC_STATE_CV_RUN:
        /* Cascade CC-CV feedback is executed by the ADC callback. */
        break;

    default:
        /* OFFSET_CAL and unknown states are not implemented in this release.
         * Do not allow them to reach the power stage. */
        dcdc_power_fault(DCDC_FAULT_CONFIG, now_ms);
        return;
    }

    if (s_status.mode != DCDC_MODE_CC_CV) {
        /* The reference is produced by the 1 ms supervisor/ramp, not by the
         * 10 kHz interrupt. */
        s_status.current_reference_ma = s_ramp_current_ma;
        s_status.current_reference_limit_ma = s_config.current_max_ma;
        (void)DCDC_ControllerSetCurrentReference(s_ramp_current_ma);
    }

    s_last_process_ms = now_ms;
}

/** @brief Execute the 10 kHz CC tick and schedule the 5 kHz CV tick. */
void DCDC_PowerControlTick(void)
{
    if (s_status.state != DCDC_STATE_OPEN_LOOP &&
        s_status.state != DCDC_STATE_CC_START &&
        s_status.state != DCDC_STATE_CC_RUN &&
        s_status.state != DCDC_STATE_CV_RUN) {
        return;
    }
    s_current_tick_count++;
    if (++s_fast_tick_divider >= DCDC_VOLTAGE_TICK_DIVIDER) {
        s_fast_tick_divider = 0U;
        if (s_status.mode == DCDC_MODE_CC_CV) {
            s_voltage_tick_count++;
            const DCDC_ControllerResult_t voltage_result =
                DCDC_ControllerSlowVoltageTick(dcdc_voltage_get_raw_fast(),
                                               s_cv_current_limit_ma);
            if (voltage_result == DCDC_CONTROLLER_INVALID) {
                s_fast_fault = DCDC_FAULT_CONFIG;
                s_fast_fault_pending = true;
                (void)phase_pwm_set_duty_permille_fast(
                    DCDC_DUTY_MIN_PERMILLE);
                return;
            }
            DCDC_ControllerStatus_t controller_status;
            if (DCDC_ControllerGetStatus(&controller_status)) {
                s_status.current_reference_ma =
                    controller_status.current_reference_ma;
                s_status.current_reference_limit_ma =
                    controller_status.current_reference_limit_ma;
            }
        }
    }

    const DCDC_ControllerResult_t current_result =
        DCDC_ControllerFastCurrentTick(
            dcdc_current_get_raw_fast(),
            dcdc_voltage_get_raw_protection_fast());
    if (current_result == DCDC_CONTROLLER_OVERVOLTAGE ||
        current_result == DCDC_CONTROLLER_OVERCURRENT) {
        s_fast_fault = (current_result == DCDC_CONTROLLER_OVERVOLTAGE)
            ? DCDC_FAULT_OVERVOLTAGE : DCDC_FAULT_OVERCURRENT;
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

void DCDC_PowerGetControlTickCounts(uint32_t *current_ticks,
                                    uint32_t *voltage_ticks)
{
    if (current_ticks != NULL) {
        *current_ticks = s_current_tick_count;
    }
    if (voltage_ticks != NULL) {
        *voltage_ticks = s_voltage_tick_count;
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
    return s_status.state == DCDC_STATE_IDLE ||
           s_status.state == DCDC_STATE_PROTECTION_RECOVERY;
}

uint16_t DCDC_PowerGetDutyFast(void)
{
    return s_status.duty_permille;
}
