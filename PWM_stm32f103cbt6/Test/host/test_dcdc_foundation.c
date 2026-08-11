#include <assert.h>
#include <stdint.h>

#include "dcdc_config.h"
#include "dcdc_controller.h"
#include "pi_controller.h"
#include "phase_pwm_calc.h"

uint32_t adc_get_vdd_uv(void)
{
    return 3300000UL;
}

int32_t dcdc_current_raw_to_ma_fast(uint16_t raw)
{
    return (int32_t)raw;
}

static void test_config_and_conversion(void)
{
    DCDC_RuntimeConfig_t config;
    DCDC_AdcCalibration_t calibration = {
        .vdda_uv = 3300000UL,
        .vrefint_raw = 1489U,
        .current_offset_raw = 100,
        .current_gain_num = 1,
        .current_gain_den = 1,
        .cell_gain_num = 1U,
        .cell_gain_den = 1U,
        .valid = 1U
    };

    DCDC_ConfigReset(&config);
    assert(DCDC_ConfigValidate(&config) != 0U);
    assert(config.duty_max_permille == DCDC_DUTY_MAX_PERMILLE);
    assert(DCDC_ConfigValidate(&(DCDC_RuntimeConfig_t){
        .duty_max_permille = DCDC_DUTY_MAX_PERMILLE + 1U,
        .soft_start_time_ms = 1U,
        .soft_stop_time_ms = 1U
    }) == 0U);

    assert(DCDC_ConvertVrefToVddaUv(1500U) == 3276000UL);
    assert(DCDC_ConvertPa6ToVoutMv(2048U, 3300000UL) > 25000UL);
    assert(DCDC_ConvertPa7ToCurrentMa(110U, 3300000UL, &calibration) == 25);
    assert(DCDC_ConvertCellToMv(4095U, 3300000UL, &calibration) == 3300U);
}

static void test_pi_limits(void)
{
    PI_Controller_t pi = {
        .kp = 1000,
        .ki = 0,
        .integrator_min = 0,
        .integrator_max = 450,
        .output_min = 0,
        .output_max = 450,
        .sample_period_us = 1000U
    };

    PI_Init(&pi, &pi);
    assert(PI_Update(&pi, 1000, 1000U) == 450);
    assert(pi.saturated != 0U);
    PI_Reset(&pi);
    assert(pi.integrator == 0);
}

static void test_config_safety_relationships(void)
{
    DCDC_RuntimeConfig_t config = g_dcdc_default_config;
    assert(DCDC_DEFAULT_CURRENT_KP == 500L);
    assert(DCDC_DEFAULT_CURRENT_KI == 200L);
    assert(DCDC_DEFAULT_VOLTAGE_KP == 350L);
    assert(DCDC_DEFAULT_VOLTAGE_KI == 80000L);
    assert(DCDC_DEFAULT_VOLTAGE_KI <= DCDC_PI_GAIN_MAX);
    config.voltage_setpoint_mv = 5000;
    config.current_setpoint_ma = 500;
    config.current_max_ma = 600;
    config.overvoltage_limit_mv = 6000;
    config.overcurrent_limit_ma = 800;
    assert(DCDC_ConfigValidate(&config) != 0U);

    config.voltage_setpoint_mv = 6000;
    assert(DCDC_ConfigValidate(&config) == 0U);
    config.voltage_setpoint_mv = 5000;
    config.current_max_ma = 900;
    assert(DCDC_ConfigValidate(&config) == 0U);
    config.current_max_ma = 600;
    config.current_kp = DCDC_PI_GAIN_MAX + 1;
    assert(DCDC_ConfigValidate(&config) == 0U);
    config.current_kp = -1;
    assert(DCDC_ConfigValidate(&config) == 0U);
}

static void test_fast_pi_matches_generic(void)
{
    PI_Controller_t generic = {
        .kp = DCDC_DEFAULT_CURRENT_KP,
        .ki = DCDC_DEFAULT_CURRENT_KI,
        .integrator_min = 0,
        .integrator_max = DCDC_DUTY_MAX_PERMILLE,
        .output_min = 0,
        .output_max = DCDC_DUTY_MAX_PERMILLE,
        .sample_period_us = DCDC_CONTROL_LOOP_PERIOD_US
    };
    PI_Controller_t fast = generic;
    PI_Init(&generic, &generic);
    PI_Init(&fast, &fast);
    PI_PrepareFast(&fast, DCDC_CONTROL_LOOP_PERIOD_NS);

    for (uint32_t i = 0U; i < 100U; i++) {
        const int32_t a = PI_UpdateNs(
            &generic, 100, DCDC_CONTROL_LOOP_PERIOD_NS);
        const int32_t b = PI_UpdateFast(&fast, 100);
        const int32_t difference = (a > b) ? (a - b) : (b - a);
        assert(difference <= 1);
    }
    assert(fast.saturated == 0U);
}

static void test_dynamic_limit_anti_windup(void)
{
    PI_Controller_t pi = {
        .kp = 0,
        .ki = 1000,
        .integrator_min = 0,
        .integrator_max = 1000,
        .output_min = 0,
        .output_max = 1000,
        .sample_period_us = 1000U
    };
    PI_Init(&pi, &pi);
    for (uint32_t i = 0U; i < 20U; i++) {
        assert(PI_UpdateLimited(&pi, 1000, 1000U, 0, 0) == 0);
    }
    assert(pi.integrator == 0);
    assert(PI_UpdateLimited(&pi, 1000, 1000U, 0, 1000) == 1);
}

static void test_current_calibration_fast_parity(void)
{
    const DCDC_AdcCalibration_t calibration = {
        .current_offset_raw = 5,
        .current_gain_num = 105,
        .current_gain_den = 100,
        .valid = 1U
    };
    const uint16_t raw = 356U;
    const int32_t telemetry = DCDC_ConvertPa7ToCurrentMa(
        raw, 3300000UL, &calibration);
    const int32_t scale = DCDC_CalculatePa7MaPerRawQ16(
        3300000UL, &calibration);
    const int32_t fast = (int32_t)(((int64_t)
        ((int32_t)raw - calibration.current_offset_raw) * scale) >> 16);
    const int32_t difference = (telemetry > fast)
        ? (telemetry - fast) : (fast - telemetry);
    assert(difference <= 1);
}

static DCDC_RuntimeConfig_t controller_test_config(void)
{
    DCDC_RuntimeConfig_t config = g_dcdc_default_config;
    config.voltage_setpoint_mv = 5000;
    config.current_setpoint_ma = 500;
    config.current_max_ma = 600;
    config.overvoltage_limit_mv = 6000;
    config.overcurrent_limit_ma = 800;
    return config;
}

static void test_cc_cv_soft_limit_and_fault_classification(void)
{
    DCDC_RuntimeConfig_t config = controller_test_config();
    DCDC_ControllerStatus_t status;
    assert(DCDC_ControllerInit(&config));
    assert(DCDC_ControllerSetMode(DCDC_CONTROL_MODE_CC_CV));
    DCDC_ControllerReset();

    assert(DCDC_ControllerSlowVoltageTick(0U, 6) ==
           DCDC_CONTROLLER_OK);
    assert(DCDC_ControllerGetStatus(&status));
    assert(status.current_reference_ma <= 6);
    assert(status.current_reference_limit_ma == 6);

    DCDC_ControllerReset();
    assert(DCDC_ControllerFastCurrentTick(0U, 4095U) ==
           DCDC_CONTROLLER_OK);
    assert(DCDC_ControllerFastCurrentTick(0U, 4095U) ==
           DCDC_CONTROLLER_OVERVOLTAGE);

    DCDC_ControllerReset();
    assert(DCDC_ControllerFastCurrentTick(801U, 0U) ==
           DCDC_CONTROLLER_OVERCURRENT);
}

static void test_pwm_permille(void)
{
    phase_pwm_calc_result_t result;
    assert(phase_pwm_calc_permille(72000000UL,
                                   DCDC_PWM_FREQUENCY_HZ,
                                   DCDC_DUTY_MAX_PERMILLE,
                                   100U,
                                   &result) == PWM_OK);
    assert(result.pulse_ticks > 0U);
    assert(phase_pwm_calc_permille(72000000UL,
                                   DCDC_PWM_FREQUENCY_HZ,
                                   PHASE_PWM_MAX_DUTY_PERMILLE + 1U,
                                   100U,
                                   &result) == PWM_ERR_DUTY);
}

int main(void)
{
    test_config_and_conversion();
    test_pi_limits();
    test_config_safety_relationships();
    test_fast_pi_matches_generic();
    test_dynamic_limit_anti_windup();
    test_current_calibration_fast_parity();
    test_cc_cv_soft_limit_and_fault_classification();
    test_pwm_permille();
    return 0;
}
